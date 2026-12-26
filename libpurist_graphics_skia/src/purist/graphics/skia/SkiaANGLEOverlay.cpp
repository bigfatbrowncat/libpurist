// The ANGLE-over-D3D11 Skia overlay (Windows) — the port of libgamewindow's
// win32 renderer (platform/win32/renderer.cpp): the GL (GLES) on ANGLE over
// the WindowWin32 display backend's D3D11 device. See the header for the
// lifecycle and the threading model.
#include "SkiaANGLEOverlay.h"

#include <include/gpu/ganesh/GrDirectContext.h>
#include <include/gpu/ganesh/GrBackendSurface.h>
#include <include/gpu/ganesh/SkSurfaceGanesh.h>
#include <include/gpu/ganesh/gl/GrGLBackendSurface.h>
#include <include/gpu/ganesh/gl/GrGLDirectContext.h>
#include <include/gpu/ganesh/gl/GrGLInterface.h>
#include <include/gpu/ganesh/gl/egl/GrGLMakeEGLInterface.h>
// GR_GL_RGBA8 for the GrGLFramebufferInfo format below: a Skia-internal
// header, but pure #defines, and the skia root is on the include path (the
// same include Skia's own tools use for this constant).
#include "src/gpu/ganesh/gl/GrGLDefines.h"

#include <include/core/SkColorSpace.h>
#include <include/core/SkImageInfo.h>

// Declare the EGL/ANGLE extension entry points (eglCreateDeviceANGLE,
// eglReleaseDeviceANGLE, ...) as real prototypes: eglext_angle.h emits them
// only under this macro (otherwise just the function-pointer typedefs).
#ifndef EGL_EGLEXT_PROTOTYPES
#define EGL_EGLEXT_PROTOTYPES
#endif
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <EGL/eglext_angle.h>

#include <d3d11.h>

#include <cstdio>
#include <stdexcept>

namespace purist::graphics::skia {

SkiaANGLEOverlay::SkiaANGLEOverlay() = default;

SkiaANGLEOverlay::~SkiaANGLEOverlay() {
    // The SkSurface and the GrDirectContext issue GL calls as they are
    // destroyed; keep the ANGLE context current on the pbuffer while they
    // run (the renderer's platformPreContextDestroy role).
    if (m_display != nullptr && m_context != nullptr &&
        m_eglSurface != nullptr) {
        eglMakeCurrent((EGLDisplay)m_display, (EGLSurface)m_eglSurface,
                       (EGLSurface)m_eglSurface, (EGLContext)m_context);
    }
    m_surface = nullptr;
    m_gr = nullptr;

    // What remains: the EGL stack and our reference to the scene texture.
    shutdownEgl();
}

void SkiaANGLEOverlay::shutdownEgl() {
    if (m_display != nullptr) {
        eglMakeCurrent((EGLDisplay)m_display, EGL_NO_SURFACE, EGL_NO_SURFACE,
                       EGL_NO_CONTEXT);
        if (m_eglSurface != nullptr) {
            eglDestroySurface((EGLDisplay)m_display, (EGLSurface)m_eglSurface);
            m_eglSurface = nullptr;
        }
        if (m_context != nullptr) {
            eglDestroyContext((EGLDisplay)m_display, (EGLContext)m_context);
            m_context = nullptr;
        }
        eglTerminate((EGLDisplay)m_display);
        m_display = nullptr;
        m_config = nullptr;
    }
    if (m_eglDevice != nullptr) {
        eglReleaseDeviceANGLE((EGLDeviceEXT)m_eglDevice);
        m_eglDevice = nullptr;
    }
    if (m_sceneTex != nullptr) {
        m_sceneTex->Release();
        m_sceneTex = nullptr;
    }
    m_d3dDevice = nullptr;
    m_inited = false;
}

void SkiaANGLEOverlay::initEglStack(ID3D11Device* device) {
    // The ANGLE device AddRefs m_d3dDevice (released by eglReleaseDeviceANGLE
    // at shutdown); textures created on m_d3dDevice are visible to ANGLE
    // without any sharing.
    m_d3dDevice = device;

    EGLDeviceEXT eglDevice = eglCreateDeviceANGLE(EGL_D3D11_DEVICE_ANGLE,
                                                  reinterpret_cast<void*>(m_d3dDevice), nullptr);
    if (eglDevice == EGL_NO_DEVICE_EXT) {
        fprintf(stderr, "[purist] eglCreateDeviceANGLE (D3D11) failed\n");
        throw std::runtime_error("SkiaANGLEOverlay: eglCreateDeviceANGLE (D3D11) failed");
    }
    m_eglDevice = eglDevice;

    EGLDisplay display = eglGetPlatformDisplay(EGL_PLATFORM_DEVICE_EXT,
                                               reinterpret_cast<void*>(m_eglDevice), nullptr);
    if (display == EGL_NO_DISPLAY) {
        fprintf(stderr, "[purist] eglGetPlatformDisplay (ANGLE) failed\n");
        shutdownEgl();
        throw std::runtime_error("SkiaANGLEOverlay: eglGetPlatformDisplay (ANGLE) failed");
    }
    m_display = display;

    EGLint major = 0, minor = 0;
    if (!eglInitialize(m_display, &major, &minor) ||
        eglBindAPI(EGL_OPENGL_ES_API) == EGL_FALSE) {
        fprintf(stderr, "[purist] EGL initialize/bind failed (display %p)\n",
                (void*)m_display);
        shutdownEgl();
        throw std::runtime_error("SkiaANGLEOverlay: EGL initialize/bind failed");
    }

    const EGLint cfgAttribs[] = {
            EGL_SURFACE_TYPE,    EGL_PBUFFER_BIT,
            EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT | EGL_OPENGL_ES3_BIT,
            EGL_RED_SIZE, 8,
            EGL_GREEN_SIZE, 8,
            EGL_BLUE_SIZE, 8,
            EGL_ALPHA_SIZE, 8,
            EGL_NONE
    };
    EGLint numConfigs = 0;
    EGLConfig config = nullptr;
    if (!eglChooseConfig(m_display, cfgAttribs, &config, 1, &numConfigs) ||
        numConfigs < 1) {
        fprintf(stderr, "[purist] eglChooseConfig (RGBA8888 pbuffer) failed\n");
        shutdownEgl();
        throw std::runtime_error("SkiaANGLEOverlay: eglChooseConfig (RGBA8888 pbuffer) failed");
    }
    m_config = config;

    const EGLint ctxAttribs[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    EGLContext context = eglCreateContext(m_display, m_config, EGL_NO_CONTEXT, ctxAttribs);
    if (context == EGL_NO_CONTEXT) {
        fprintf(stderr, "[purist] eglCreateContext (ES 3.0) failed\n");
        shutdownEgl();
        throw std::runtime_error("SkiaANGLEOverlay: eglCreateContext (ES 3.0) failed");
    }
    m_context = context;
}

void SkiaANGLEOverlay::makeScenePbuffer(ID3D11Texture2D* sceneTexture) {
    // The EGL context must not be current on the old pbuffer while it is
    // destroyed; it is re-bound to the new pbuffer on return.
    m_surface = nullptr;
    if (m_display != nullptr && m_context != nullptr) {
        eglMakeCurrent((EGLDisplay)m_display, EGL_NO_SURFACE, EGL_NO_SURFACE,
                       (EGLContext)m_context);
    }
    if (m_eglSurface != nullptr) {
        eglDestroySurface((EGLDisplay)m_display, (EGLSurface)m_eglSurface);
        m_eglSurface = nullptr;
    }
    if (m_sceneTex != nullptr) {
        m_sceneTex->Release();
        m_sceneTex = nullptr;
    }

    // Adopt the backend's scene texture: AddRef it once — the reference this
    // overlay owns, released exactly once (on the next re-point or at
    // shutdown). The backend owns its own reference and re-creates the
    // texture on resize. A second reference would keep every old
    // window-sized texture alive, so GPU memory would grow with each step
    // of a drag.
    m_sceneTex = sceneTexture;
    m_sceneTex->AddRef();

    // The pbuffer wraps the scene texture: ANGLE reads the texture's own
    // size and format (R8G8B8A8_UNORM is accepted) and requires it to live
    // on the ANGLE device — it does, since the ANGLE device was created
    // over the same D3D11 device. No attribute list needed.
    EGLSurface surface = eglCreatePbufferFromClientBuffer(
            (EGLDisplay)m_display, EGL_D3D_TEXTURE_ANGLE,
            reinterpret_cast<EGLClientBuffer>(m_sceneTex), (EGLConfig)m_config, nullptr);
    if (surface == EGL_NO_SURFACE) {
        fprintf(stderr, "[purist] eglCreatePbufferFromClientBuffer (D3D texture) failed\n");
        m_sceneTex->Release();
        m_sceneTex = nullptr;
        throw std::runtime_error("SkiaANGLEOverlay: eglCreatePbufferFromClientBuffer (D3D texture) failed");
    }
    m_eglSurface = surface;
    if (!eglMakeCurrent((EGLDisplay)m_display, m_eglSurface, m_eglSurface,
                        (EGLContext)m_context)) {
        fprintf(stderr, "[purist] eglMakeCurrent (scene pbuffer) failed\n");
        throw std::runtime_error("SkiaANGLEOverlay: eglMakeCurrent (scene pbuffer) failed");
    }
}

void SkiaANGLEOverlay::wrapSceneSurface(uint32_t w, uint32_t h) {
    // The pbuffer is the default framebuffer (FBO 0).
    //
    // The members are {fFBOID, fFormat, fProtected}: fFormat is the sized
    // internal format of the framebuffer, not a sample count. It must name
    // a real, renderable format — WrapBackendRenderTarget rejects the wrap
    // otherwise (rt.isValid() and the renderability check). GR_GL_RGBA8
    // matches the pbuffer config's RGBA8888, and the surface colorType must
    // agree with it (validated against the backend format): kRGBA_8888 is
    // also the scene texture's R8G8B8A8 byte order.
    GrGLFramebufferInfo fbInfo;
    fbInfo.fFBOID     = 0;
    fbInfo.fFormat    = GR_GL_RGBA8;
    fbInfo.fProtected = skgpu::Protected::kNo;
    const GrBackendRenderTarget rt = GrBackendRenderTargets::MakeGL(
            (int)w, (int)h, /*sampleCnt=*/0, /*stencilBits=*/0, fbInfo);
    m_surface = SkSurfaces::WrapBackendRenderTarget(
            m_gr.get(), rt, kTopLeft_GrSurfaceOrigin,
            kRGBA_8888_SkColorType, SkColorSpace::MakeSRGB(), nullptr);
    if (!m_surface) {
        fprintf(stderr, "[purist] wrapping the scene pbuffer as a SkSurface failed\n");
        throw std::runtime_error("SkiaANGLEOverlay: wrapping the scene pbuffer as a SkSurface failed");
    }
}

void SkiaANGLEOverlay::setNativeSceneTexture(ID3D11Device* device, ID3D11Texture2D* sceneTexture,
                                             uint32_t width, uint32_t height) {
    if (sceneTexture == nullptr || width == 0 || height == 0)
        throw std::logic_error("SkiaANGLEOverlay: setNativeSceneTexture needs a texture with a size");

    if (!m_inited) {
        // First hook call (the renderer's platformInit role): build the ANGLE
        // EGL stack over the device, then bind the pbuffer over the scene
        // texture — the GrDirectContext queries GL as it is created, so the
        // context must already be current on the pbuffer when m_gr is made.
        initEglStack(device);
        makeScenePbuffer(sceneTexture);

        // The GL interface assembles its function pointers through the global
        // eglGetProcAddress — ANGLE's, from the import library. Never
        // GrGLMakeNativeInterface() on Windows: that is the WGL/opengl32 path
        // and fails on ANGLE.
        sk_sp<const GrGLInterface> iface = GrGLInterfaces::MakeEGL();
        if (!iface) {
            shutdownEgl();
            throw std::runtime_error("SkiaANGLEOverlay: GrGLInterfaces::MakeEGL failed");
        }
        m_gr = GrDirectContexts::MakeGL(iface);
        if (!m_gr) {
            shutdownEgl();
            throw std::runtime_error("SkiaANGLEOverlay: GrDirectContexts::MakeGL failed");
        }
        m_inited = true;
    } else {
        // A scene-texture re-creation (the renderer's platformResize role):
        // release the old pbuffer / texture reference and adopt the new one
        // (m_gr already exists; it stays current across the re-point).
        makeScenePbuffer(sceneTexture);
    }

    // m_gr now exists — wrap the pbuffer (the default framebuffer, FBO 0)
    // as the Skia surface.
    wrapSceneSurface(width, height);
    m_w = width;
    m_h = height;
}

bool SkiaANGLEOverlay::updateBuffer(uint32_t w, uint32_t h) {
    // Bind the ANGLE context to the pbuffer (idempotent: it is already
    // current from the previous frame or the resize — the renderer's
    // platformPrepareView role).
    if (m_display != nullptr && m_context != nullptr && m_eglSurface != nullptr) {
        eglMakeCurrent((EGLDisplay)m_display, (EGLSurface)m_eglSurface,
                       (EGLSurface)m_eglSurface, (EGLContext)m_context);
    }
    // The surface only changes through setNativeSceneTexture (a scene-texture
    // re-creation re-points it), so nothing was refreshed this frame.
    (void)w;
    (void)h;
    return false;
}

const sk_sp<SkSurface> SkiaANGLEOverlay::getSkiaSurface() const {
    return m_surface;
}

const sk_sp<GrDirectContext> SkiaANGLEOverlay::getSkiaContext() const {
    return m_gr;
}

}  // namespace purist::graphics::skia
#include "SkiaEGLOverlay.h"

#include <include/core/SkColorSpace.h>
#include <include/core/SkSurface.h>
#include <include/gpu/ganesh/GrDirectContext.h>
#include <include/gpu/ganesh/GrBackendSurface.h>
#include <include/gpu/ganesh/SkSurfaceGanesh.h>
#include <include/gpu/ganesh/gl/GrGLTypes.h>
#include <include/gpu/ganesh/gl/GrGLInterface.h>
#include <include/gpu/ganesh/gl/GrGLBackendSurface.h>
#include <include/gpu/ganesh/gl/GrGLAssembleInterface.h>
#include <include/gpu/ganesh/gl/egl/GrGLMakeEGLInterface.h>
#include <src/gpu/ganesh/gl/GrGLDefines.h>

#define GL_GLEXT_PROTOTYPES 1
#include <GLES2/gl2.h>

#include <EGL/egl.h>

#include <string>
#include <iostream>
#include <cassert>
#include <cstdio>

namespace purist::graphics::skia {

GrGLGetProc SkiaEGLOverlay::s_glProc = nullptr;
void *SkiaEGLOverlay::s_glCtx = nullptr;

// Fallback get-proc for ordinary linked builds (the EGL/GLESv2 libraries
// come in through purist_graphics): resolve every GL entry point at runtime
// through eglGetProcAddress, which keeps the interface assembly loader-
// independent.  The explicit setGLProc() path stays for a fully static shell
// that dlopen's its own GL library.
static GrGLFuncPtr eglGetProcFallback(void* /*ctx*/, const char name[]) {
    return reinterpret_cast<GrGLFuncPtr>(eglGetProcAddress(name));
}

void SkiaEGLOverlay::setGLProc(GrGLGetProc proc, void *ctx) {
    s_glProc = proc;
    s_glCtx = ctx;
}

SkiaEGLOverlay::~SkiaEGLOverlay() {
    sSurface = nullptr;
    sTargets.clear();
    sContext = nullptr;
}

const sk_sp<SkSurface> SkiaEGLOverlay::getSkiaSurface() const {
    return sSurface;
}

const sk_sp<GrDirectContext> SkiaEGLOverlay::getSkiaContext() const {
    return sContext;
}

bool SkiaEGLOverlay::updateBuffer(uint32_t w, uint32_t h) {
    if (sContext == nullptr || sContext->abandoned()) {
        // TODO When the context is recreated, all SkImage objects become invalid! SO SOME SIGNAL SHOULD BE PASSED TO THE CLIENT!

        // A fully static shell has no linked GL symbols: it dlopen's the GL
        // library and hands us a get-proc callback via setGLProc().  The
        // interface MUST be assembled from a callback --
        // GrGLMakeAssembledGLESInterface does pure runtime lookups and
        // creates NO link-time references to gl* entry points.  We must never
        // call GrGLInterfaces::MakeEGL(): that object takes the address of
        // every gl* entry point, producing hard link-time references a fully
        // static shell cannot satisfy.  Ordinary linked builds install no
        // callback; they resolve through eglGetProcAddress instead.
        const GrGLGetProc getProc = s_glProc != nullptr ? s_glProc
                                                        : eglGetProcFallback;
        auto interface = GrGLMakeAssembledGLESInterface(s_glCtx, getProc);
        sContext = GrDirectContexts::MakeGL(interface);
        if (sContext == nullptr)
            throw std::runtime_error(
                "SkiaEGLOverlay: failed to create GrDirectContext from the "
                "assembled GLES interface");

        // A fresh context invalidates every GL object, including the FBOs the
        // cached surfaces wrap, and the FBO ids may be recycled.  Drop them all.
        sSurface = nullptr;
        sTargets.clear();
        sLastFbo = 0;
    }

    assert(sSurface == nullptr || (sSurface->width() > 0 && sSurface->height() > 0));

    // The FBO currently bound by eglMakeCurrent() (called from
    // EGLTargetSurfaceImpl::makeCurrent() for the framebuffer this frame's
    // draw() will flip to).  Every display -- and every back buffer behind a
    // display -- has its own FBO, so the Skia surface MUST follow this value;
    // otherwise a second display (or the other back buffer) would keep drawing
    // into a stale surface bound to the wrong framebuffer.
    GrGLint buffer;
    glGetIntegerv(/*interface,*/ GR_GL_FRAMEBUFFER_BINDING, &buffer);
    const uint32_t fbo = (uint32_t)buffer;

    // Throttled trace of the bound FBO.  The first few calls reveal the
    // warm-up pattern (how many distinct FBOs the displays cycle through);
    // after that one line every 250 calls confirms the binding keeps
    // alternating per display instead of sticking to a single stale FBO.
    if (++sCalls <= 8 || sCalls % 250 == 0) {
        printf("updateBuffer #%u: FBO %u %ux%u\n", sCalls, fbo, w, h);
        fflush(stdout);
    }

    // Reuse the cached surface for this exact FBO + size.  A double-buffered
    // display alternates between two FBOs, so after the first two frames the
    // cache always hits and no reallocation happens.
    for (const TargetEntry& entry : sTargets) {
        if (entry.fboId == fbo && entry.width == w && entry.height == h) {
            const bool refreshed = (fbo != sLastFbo);
            sSurface = entry.surface;
            sLastFbo = fbo;
            return refreshed;
        }
    }

    // No cached surface for this FBO yet: wrap it in a new Skia render target.
    printf("Allocating EGL surface for FBO %u: %ux%u\n", fbo, w, h);
    fflush(stdout);

    GrGLFramebufferInfo framebufferInfo;

    // Wrap the frame buffer object attached to the screen in a Skia render target so Skia can
    // render to it
    // We are always using OpenGL and we use RGBA8 internal format for both RGBA and BGRA configs in OpenGL.
    //(replace line below with this one to enable correct color spaces) framebufferInfo.fFormat = GL_SRGB8_ALPHA8;
    framebufferInfo.fFormat = GR_GL_RGBA8;
    framebufferInfo.fFBOID = (GrGLuint)fbo;

    SkColorType colorType = kRGBA_8888_SkColorType;

    // The origin flag stays kTopLeft: toggling it was tested on the RG353M
    // and made no observable difference — the flag only feeds shader-side
    // origin semantics (SkSLCompiler's rtFlip/rtAdjust for dFdy,
    // sk_Clockwise and sk_FragCoord), not the geometry. The KMS GL chain
    // presents the canvas vertically flipped regardless of the flag (see
    // GrGLProgram::setRenderTargetState for the origin convention). The game
    // renderer draws its y-up world into this y-down canvas uncompensated
    // (vertically mirrored), and the chain's flip orients it — the same net
    // effect as the proven pre-purist shell (kTopLeft + explicit per-frame
    // flip). DisplayContentsHandlerForSkia::drawIntoBuffer applies the mirror
    // compensation for the window platforms instead (their chains don't
    // flip).
    GrRecordingContext* recContext = sContext.get();

    sk_sp<SkSurface> surface = SkSurfaces::WrapBackendRenderTarget(recContext,
        GrBackendRenderTargets::MakeGL(w, h,
            0, // sample count
            0, // stencil bits
            framebufferInfo),
        kTopLeft_GrSurfaceOrigin,
        colorType,
        nullptr,
        nullptr);

    if (surface == nullptr) {
        throw std::runtime_error("Can not create Skia surface.");
    }

    // Defensive bound: FBO ids are recycled by the GL driver, so the cache
    // should stay tiny; if it ever grows unexpectedly large (e.g. a context
    // churn loop) drop everything and rebuild lazily.
    if (sTargets.size() >= 32)
        sTargets.clear();

    const bool refreshed = true;
    sTargets.push_back(TargetEntry{ fbo, w, h, surface });
    sSurface = surface;
    sLastFbo = fbo;
    return refreshed;
}

}
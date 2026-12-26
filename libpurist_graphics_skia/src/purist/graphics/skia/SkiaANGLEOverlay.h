// ============================================================================
//  The ANGLE-over-D3D11 Skia overlay (Windows).
//  ---------------------------------------------------------------------------
//  A port of libgamewindow's win32 renderer (platform/win32/renderer.cpp) —
//  the GL (GLES) on ANGLE over the display backend's D3D11 device: this
//  overlay creates the ANGLE EGL device on top of the same D3D11 device
//  (eglCreateDeviceANGLE), an EGL display + ES 3.0 context, and a pbuffer
//  over the scene texture (eglCreatePbufferFromClientBuffer,
//  EGL_D3D_TEXTURE_ANGLE — ANGLE reads the texture's own size and format);
//  the Skia surface wraps that pbuffer as the default framebuffer (FBO 0).
//  The WindowWin32 display backend then blits the scene texture to the swap
//  chain's back buffer and presents it through DirectComposition — the same
//  D3D11 immediate context as Skia's, on the same thread, so D3D11's command
//  ordering is the sync and the swap chain's Present is the present.
//
//  Lifecycle: the overlay is created uninited by createSkiaOverlay (the
//  DisplayContentsHandlerForSkia constructor runs before the WindowWin32
//  backend — and its D3D11 device — exists). The backend adopts the overlay
//  through DisplayContentsHandler::setNativeGraphicsContext(device,
//  sceneTexture, w, h) once it has created the device + scene texture and
//  before the first drawIntoBuffer: the first hook call builds the EGL stack
//  and binds the pbuffer; every later call (a scene-texture re-creation, the
//  renderer's platformResize role) re-points the pbuffer at the new texture.
//
//  Threading: the Win32 (UI) thread owns Skia — single-threaded (direct-
//  context Ganesh: draws submit inline on the caller), driven from the
//  backend's frame pump once per displayed frame.
//
//  The header deliberately carries no EGL/D3D11 includes: the EGL handles
//  are void* (the EGL spec typedefs them as void*; the sentinels EGL_NO_*
//  are 0) and the D3D11 types are forward-declared, so the header also
//  compiles on the platforms that never build this overlay (the .cpp — the
//  only file that includes the real headers — is compiled on Windows only).
// ============================================================================
#pragma once

#include <purist/graphics/skia/SkiaOverlay.h>

#include <cstdint>

// Forward declarations (the real types come from <d3d11.h> in the .cpp).
struct ID3D11Device;
struct ID3D11Texture2D;

namespace purist::graphics::skia {

class SkiaANGLEOverlay : public SkiaOverlay {
public:
	SkiaANGLEOverlay();
	~SkiaANGLEOverlay() override;

	// Forbidding object copying
	SkiaANGLEOverlay(const SkiaANGLEOverlay&) = delete;
	SkiaANGLEOverlay& operator=(const SkiaANGLEOverlay&) = delete;

	const sk_sp<SkSurface> getSkiaSurface() const override;
	const sk_sp<GrDirectContext> getSkiaContext() const override;

	SkiaEGLOverlay* asEGLOverlay() override { return nullptr; }
	SkiaRasterOverlay* asRasterOverlay() override { return nullptr; }
	SkiaVulkanOverlay* asVulkanOverlay() override { return nullptr; }
	SkiaANGLEOverlay* asANGLEOverlay() override { return this; }

	// The DisplayContentsHandler::setNativeGraphicsContext hook (the
	// WindowWin32 backend calls it once after it created the D3D11 device +
	// the scene texture, and again on every scene-texture re-creation):
	//   - first call: builds the ANGLE EGL stack over `device` and binds the
	//     pbuffer over `sceneTexture` (the renderer's platformInit role);
	//   - later calls: releases the old pbuffer / texture reference and
	//     adopts the new texture (the renderer's platformResize role).
	// The overlay AddRefs `sceneTexture` once and releases it exactly once
	// (the backend owns its own reference). Throws std::runtime_error on
	// failure (the ANGLE stack / pbuffer creation).
	void setNativeSceneTexture(ID3D11Device* device, ID3D11Texture2D* sceneTexture,
	                           uint32_t width, uint32_t height);

	// The per-frame target update (the DisplayContentsSkia drawIntoBuffer
	// branch): re-binds the EGL context to the pbuffer (idempotent — it is
	// already current from the previous frame; the renderer's
	// platformPrepareView role) and reports the render target. The surface
	// itself only changes through setNativeSceneTexture (a resize re-points
	// it), so `refreshed` is always false here.
	bool updateBuffer(uint32_t w, uint32_t h);

private:
	// Build the ANGLE EGL stack over the display backend's D3D11 device
	// (eglCreateDeviceANGLE → eglGetPlatformDisplay → eglInitialize →
	// eglBindAPI → eglChooseConfig → eglCreateContext). Throws on failure.
	void initEglStack(ID3D11Device* device);

	// (Re)create the EGL pbuffer over `sceneTexture` and bind the EGL context
	// to it. The context must not be current on the old pbuffer while it is
	// destroyed; it is re-bound to the new one on return. Throws on failure.
	void makeScenePbuffer(ID3D11Texture2D* sceneTexture);

	// Wrap the bound pbuffer (the default framebuffer, FBO 0) as the Skia
	// surface. Needs m_gr — which setNativeSceneTexture creates only after
	// the first pbuffer is bound. Throws on failure.
	void wrapSceneSurface(uint32_t w, uint32_t h);

	// Tear the EGL stack down (makeCurrent none → destroy surface → destroy
	// context → eglTerminate → eglReleaseDeviceANGLE) and release our
	// reference to the scene texture. Idempotent; called by the destructor.
	void shutdownEgl();

	// The display backend's ID3D11Device* (the ANGLE EGL device is created on
	// top of it; we hold no reference of our own — the ANGLE device AddRefs
	// it and eglReleaseDeviceANGLE releases it).
	ID3D11Device* m_d3dDevice = nullptr;

	// The ANGLE EGL stack over m_d3dDevice. The handles are void* (the EGL
	// spec typedefs EGLDisplay/EGLSurface/EGLContext/EGLConfig/EGLDeviceEXT
	// as void*; the EGL_NO_* sentinels are 0) so the header stays free of
	// the EGL headers (see the file header).
	void* m_eglDevice  = nullptr;
	void* m_display    = nullptr;
	void* m_config     = nullptr;
	void* m_context    = nullptr;
	void* m_eglSurface = nullptr;

	// Our reference to the scene texture (AddRef'd once from the hook's
	// argument; the backend owns its own reference and re-creates the
	// texture on resize).
	ID3D11Texture2D* m_sceneTex = nullptr;

	sk_sp<GrDirectContext> m_gr = nullptr;
	sk_sp<SkSurface> m_surface = nullptr;

	uint32_t m_w = 0, m_h = 0;
	bool m_inited = false;  // the EGL stack is up
};

}  // namespace purist::graphics::skia
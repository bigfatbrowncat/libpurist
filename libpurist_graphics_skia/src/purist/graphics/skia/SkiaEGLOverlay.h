#pragma once

#include <purist/graphics/skia/SkiaOverlay.h>

#include <include/gpu/ganesh/gl/GrGLAssembleInterface.h>

#include <cstdint>
#include <vector>

namespace purist::graphics::skia {

class SkiaEGLOverlay : public SkiaOverlay {
private:
	sk_sp<GrDirectContext> sContext = nullptr;

	// The surface for the framebuffer bound in the *current* frame; this is
	// what getSkiaSurface() hands back.  It is (re)selected by updateBuffer()
	// from the per-FBO cache below on every call.
	sk_sp<SkSurface> sSurface = nullptr;

	// One entry per distinct GL framebuffer the overlay has been asked to
	// render into.  eglMakeCurrent() (EGLTargetSurfaceImpl::makeCurrent)
	// binds a different FBO per display *and* per back buffer, so a single
	// cached surface (as this class used to keep) would draw every display
	// into whichever FBO happened to be bound at the last (re)allocation --
	// e.g. after an HDMI hotplug the internal panel would keep rendering into
	// the HDMI buffer and never update.  Instead we cache one SkSurface per
	// (FBO, size) pair and always make the surface for the FBO bound this
	// frame the current one.  A double-buffered display alternates between two
	// FBOs, so after warm-up the cache always hits and no reallocation occurs.
	struct TargetEntry {
		uint32_t fboId;
		uint32_t width;
		uint32_t height;
		sk_sp<SkSurface> surface;
	};
	std::vector<TargetEntry> sTargets;

	// FBO rendered into during the previous updateBuffer() call; used to
	// report whether the render target changed this frame (the "refreshed"
	// hint handed to the contents handler).
	uint32_t sLastFbo = 0;

	// Total updateBuffer() calls, for the throttled FBO-binding trace below.
	uint32_t sCalls = 0;

	// When non-null, the GL interface is assembled from this get-proc
	// callback against s_glCtx (used by a fully static shell that dlopen's
	// the GL library and has no linked GL symbols).  When null, entry points
	// are resolved at runtime through eglGetProcAddress.
	static GrGLGetProc s_glProc;
	static void *s_glCtx;

public:
	SkiaEGLOverlay() = default;
	~SkiaEGLOverlay();

	// Install a get-proc callback + user-data (the dlopen handle) used to
	// assemble the GL interface.  Optional: without it, entry points are
	// resolved through eglGetProcAddress.  Must be called before the first
	// draw if used.
	static void setGLProc(GrGLGetProc proc, void *ctx);

	const sk_sp<SkSurface> getSkiaSurface() const override;
	const sk_sp<GrDirectContext> getSkiaContext() const override;

	SkiaEGLOverlay* asEGLOverlay() override { return this; }
	SkiaRasterOverlay* asRasterOverlay() override { return nullptr; }
	SkiaVulkanOverlay* asVulkanOverlay() override { return nullptr; }

	bool updateBuffer(uint32_t w, uint32_t h);
};

}
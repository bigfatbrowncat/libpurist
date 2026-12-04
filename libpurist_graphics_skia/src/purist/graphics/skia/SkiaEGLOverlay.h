#pragma once

#include <purist/graphics/skia/SkiaOverlay.h>

#include <include/gpu/ganesh/gl/GrGLAssembleInterface.h>

namespace purist::graphics::skia {

class SkiaEGLOverlay : public SkiaOverlay {
private:
	sk_sp<GrDirectContext> sContext = nullptr;
	sk_sp<SkSurface> sSurface = nullptr;

	// When non-null, the GL interface is assembled from this get-proc
	// callback against s_glCtx (used by a fully static shell that dlopen's
	// the GL library and has no linked GL symbols).  When null, the default
	// GrGLInterfaces::MakeEGL() is used.
	static GrGLGetProc s_glProc;
	static void *s_glCtx;

public:
	SkiaEGLOverlay() = default;
	~SkiaEGLOverlay();

	// Install a get-proc callback + user-data (the dlopen handle) to use in
	// place of the default EGL interface.  Must be called before the first
	// draw.
	static void setGLProc(GrGLGetProc proc, void *ctx);

	const sk_sp<SkSurface> getSkiaSurface() const override;
	const sk_sp<GrDirectContext> getSkiaContext() const override;

	SkiaEGLOverlay* asEGLOverlay() override { return this; }
	SkiaRasterOverlay* asRasterOverlay() override { return nullptr; }

	bool updateBuffer(uint32_t w, uint32_t h);
};

}
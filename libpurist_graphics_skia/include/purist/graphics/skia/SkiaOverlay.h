#pragma once

//#define SK_GANESH
//#define SK_GL

#include <Resource.h>

#include <purist/graphics/Backend.h>

#include <include/gpu/ganesh/gl/GrGLDirectContext.h>
#include <include/core/SkSurface.h>
#include <include/core/SkFontMgr.h>

#include <memory>
#include <vector>
#include <list>

namespace purist::graphics::skia {

class SkiaEGLOverlay;
class SkiaRasterOverlay;

class SkiaOverlay {
private:
	sk_sp<SkFontMgr> fontMgr;

public:
	SkiaOverlay();
	virtual ~SkiaOverlay() = default;

	virtual const sk_sp<SkSurface> getSkiaSurface() const = 0;
	virtual const sk_sp<GrDirectContext> getSkiaContext() const = 0;

	virtual SkiaEGLOverlay* asEGLOverlay() = 0;
	virtual SkiaRasterOverlay* asRasterOverlay() = 0;

	void createFontMgr(const std::vector<Resource>& res);
	sk_sp<SkFontMgr> getFontMgr() const { return fontMgr; }
	sk_sp<SkTypeface> getTypefaceByName(const std::string& name) const;
	std::list<SkString> getAllFontFamilyNames() const;
	sk_sp<SkTypeface> getTypefaceForCharacter(SkUnichar unichar, const std::vector<SkString>& fontFamilies, const SkFontStyle& style) const;

};

/*
 * Creates a Skia overlay for the given graphics backend: a raster overlay
 * (CPU-rendered) for GraphicsBackend::Raster and an EGL/GLES2 overlay for
 * GraphicsBackend::GLES2 (Linux). D3D11 (Win32) and Metal (macOS) overlays
 * aren't implemented yet.
 */
std::shared_ptr<SkiaOverlay> createSkiaOverlay(GraphicsBackend backend);

}
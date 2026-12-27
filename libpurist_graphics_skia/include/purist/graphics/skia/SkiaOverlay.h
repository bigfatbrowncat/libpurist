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
class SkiaVulkanOverlay;
class SkiaANGLEOverlay;
class SkiaMetalOverlay;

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
	virtual SkiaVulkanOverlay* asVulkanOverlay() = 0;
	// The ANGLE-over-D3D11 overlay (Windows). Unlike the three above it is
	// not pure: the other overlays simply do not adopt one (the default
	// returns nullptr), so their classes need no override.
	virtual SkiaANGLEOverlay* asANGLEOverlay() { return nullptr; }
	// The Metal overlay (macOS) — the same non-pure pattern (the default
	// returns nullptr; only SkiaMetalOverlay adopts one).
	virtual SkiaMetalOverlay* asMetalOverlay() { return nullptr; }

	void createFontMgr(const std::vector<Resource>& res);
	sk_sp<SkFontMgr> getFontMgr() const { return fontMgr; }
	sk_sp<SkTypeface> getTypefaceByName(const std::string& name) const;
	std::list<SkString> getAllFontFamilyNames() const;
	sk_sp<SkTypeface> getTypefaceForCharacter(SkUnichar unichar, const std::vector<SkString>& fontFamilies, const SkFontStyle& style) const;

};

/*
 * Creates a Skia overlay for the given graphics backend: a raster overlay
 * (CPU-rendered) for GraphicsBackend::Raster, an EGL/GLES2 overlay for
 * GraphicsBackend::GLES2, a headless Vulkan overlay (offscreen scene
 * image + dma-buf frame export) for GraphicsBackend::Vulkan — the last one
 * only when Skia itself is Vulkan-enabled (PURIST_SKIA_BACKEND=vulkan);
 * the gles Skia libraries have no Vulkan backend to drive — and an
 * ANGLE-over-D3D11 overlay for GraphicsBackend::D3D11 (only when Skia is
 * built with the angle backend, PURIST_SKIA_BACKEND=angle-dx11; the ANGLE
 * EGL stack over the display backend's ID3D11Device is built on the first
 * setNativeGraphicsContext hook call, so the returned overlay starts
 * uninited) — and a Metal overlay for GraphicsBackend::Metal (only when
 * Skia is built with the metal backend, PURIST_SKIA_BACKEND=metal; the
 * WindowCocoa backend adopts it through the setNativeGraphicsContext hook —
 * the device + the NSView — and the game thread's init() builds the Metal
 * stack, so the returned overlay starts uninited too).
 */
std::shared_ptr<SkiaOverlay> createSkiaOverlay(GraphicsBackend backend);

}
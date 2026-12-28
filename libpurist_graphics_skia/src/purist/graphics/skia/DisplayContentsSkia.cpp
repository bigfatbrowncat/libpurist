#include <purist/graphics/skia/DisplayContentsSkia.h>
#include <purist/graphics/TargetSurface.h>
#include <purist/graphics/Display.h>
#include <purist/graphics/Mode.h>

#include "SkiaRasterOverlay.h"
#include "SkiaEGLOverlay.h"
#ifdef PURIST_SKIA_ANGLE
#include "SkiaANGLEOverlay.h"
#endif
#ifdef PURIST_SKIA_VULKAN
#include "SkiaVulkanOverlay.h"
#endif
#ifdef PURIST_SKIA_METAL
// The complete type for setNativeGraphicsContext's metal branch below (the
// overlay is only forward-declared in SkiaOverlay.h); the public header.
#include <purist/graphics/skia/SkiaMetalOverlay.h>
#endif

#include <include/core/SkCanvas.h>

namespace purist::graphics::skia {

DisplayContentsHandlerForSkia::DisplayContentsHandlerForSkia(std::shared_ptr<SkiaDisplayContentsHandler> userContentsHandler, GraphicsBackend backend)
        : userContentsHandler(userContentsHandler), skiaOverlay(createSkiaOverlay(backend)) {
}

void DisplayContentsHandlerForSkia::setSkiaOverlay(std::shared_ptr<SkiaOverlay> skiaOverlay) {
    this->skiaOverlay = skiaOverlay;
}
std::shared_ptr<SkiaOverlay> DisplayContentsHandlerForSkia::getSkiaOverlay() const { return skiaOverlay; }

std::string DisplayContentsHandlerForSkia::title() {
    return userContentsHandler->title();
}

void DisplayContentsHandlerForSkia::onFrameSync(uint32_t w, uint32_t h) {
    // The WindowCocoa backend's frame-sync hook (windowDidResize + every
    // pump): forwarded to the user handler (the threaded-mode frontend's
    // synchronous-resize repaint); the user default is a no-op.
    userContentsHandler->onFrameSync(w, h);
}

void DisplayContentsHandlerForSkia::drawIntoBuffer(std::shared_ptr<Display> display, std::shared_ptr<TargetSurface> target) {
    int tw = target->getWidth(), th = target->getHeight();

    bool refreshed;
#if defined(PURIST_SKIA_ANGLE)
    // An angle-enabled Skia build (Windows): only the ANGLE and Raster
    // overlays exist (createSkiaOverlay(GLES2/Vulkan) throws). The
    // ANGLE-over-D3D11 overlay renders into the scene texture the
    // WindowWin32 backend owns (an EGL pbuffer wrapped over it, adopted
    // through setNativeGraphicsContext); the target surface only reports
    // the scene texture's size, its mapped buffer is null.
    if (auto* angleOverlay = skiaOverlay->asANGLEOverlay()) {
        refreshed = angleOverlay->updateBuffer(tw, th);
    } else {
        auto* rasterOverlay = skiaOverlay->asRasterOverlay();
        refreshed = rasterOverlay->updateBuffer(tw, th, target->getMappedBuffer());
    }
#elif defined(PURIST_SKIA_VULKAN)
    // A Vulkan-enabled Skia build (skia_use_gl=false) has no GL code: only
    // the Vulkan and the Raster overlays exist (createSkiaOverlay(GLES2)
    // throws). The Vulkan overlay renders offscreen (its own scene image,
    // exported as a dma-buf by takePresentedFrame); it ignores the target's
    // contents.
    if (auto* vulkanOverlay = skiaOverlay->asVulkanOverlay()) {
        refreshed = vulkanOverlay->updateBuffer(tw, th);
    } else {
        auto* rasterOverlay = skiaOverlay->asRasterOverlay();
        refreshed = rasterOverlay->updateBuffer(tw, th, target->getMappedBuffer());
    }
#elif defined(PURIST_SKIA_METAL)
    // A Metal-enabled Skia build (macOS): the threaded mode never draws
    // through this callback — the game thread renders straight into the
    // CAMetalLayer's per-frame drawable (see SkiaMetalOverlay). drawIntoBuffer
    // stays dead code that must COMPILE: throw if it is ever reached.
    throw std::logic_error(
        "drawIntoBuffer is not used by the macOS threaded mode "
        "(the Metal overlay presents its own drawables)");
#else
    // A gles-enabled Skia build: only the EGL and the Raster overlays exist
    // (createSkiaOverlay(Vulkan) throws).
    if (!target->getMappedBuffer()) {
        auto* eglOverlay = skiaOverlay->asEGLOverlay();
        refreshed = eglOverlay->updateBuffer(tw, th);
    } else {
        auto* rasterOverlay = skiaOverlay->asRasterOverlay();
        refreshed = rasterOverlay->updateBuffer(tw, th, target->getMappedBuffer());
    }
#endif

    auto sSurface = skiaOverlay->getSkiaSurface();

    DisplayOrientation orientation = userContentsHandler->chooseOrientation(display, skiaOverlay);


	auto* canvas = sSurface->getCanvas();
    canvas->save();

    // The game renderer maps its y-up world into this y-down canvas without
    // compensation, so the raw scene arrives vertically mirrored on every
    // platform. Undo that here for the platforms whose presentation chain
    // passes the canvas through as-is (the Vulkan and ANGLE window backends;
    // the Metal chain presents logical = screen too, but the macOS threaded
    // mode never reaches this callback — SkiaMetalOverlay::prepareView
    // applies the same flip there). BareKMSDRM is the exception: its GL
    // presentation chain flips vertically by itself (GL's framebuffer space
    // has its origin at the bottom left while Skia's device coords have it
    // at the top left — see GrGLProgram::setRenderTargetState), so the
    // mirrored canvas must stay mirrored for the chain's flip to orient it;
    // flipping here as well would double-flip it back over.
    if (display != nullptr && display->getPlatform() != DisplayPlatform::BareKMSDRM) {
        canvas->translate(0, th);
        canvas->scale(1, -1);
    }

    if (orientation == DisplayOrientation::LEFT_VERTICAL) {
        canvas->translate(tw, 0);
        canvas->rotate(90);
        std::swap(tw, th);
    } else if (orientation == DisplayOrientation::RIGHT_VERTICAL) {
        canvas->translate(0, th);
        canvas->rotate(-90);
        std::swap(tw, th);
    }
    
    userContentsHandler->drawIntoSurface(display, skiaOverlay, tw, th, *canvas, refreshed);

    canvas->restore();

    
    auto context = skiaOverlay->getSkiaContext();
    if (context != nullptr) {
        context->flushAndSubmit();
    }
}

std::shared_ptr<Mode> DisplayContentsHandlerForSkia::chooseMode(const std::list<std::shared_ptr<Mode>>& modes, bool supportsCustom) { 
    return userContentsHandler->chooseMode(skiaOverlay, modes, supportsCustom);
}

PresentedFrame DisplayContentsHandlerForSkia::takePresentedFrame() {
#ifdef PURIST_SKIA_VULKAN
    // The Vulkan overlay exports the scene image it just rendered into as a
    // dma-buf (after waiting for the GPU; drawIntoBuffer already
    // flushAndSubmitted the draws). The caller owns the returned fd.
    if (auto* vulkanOverlay = skiaOverlay->asVulkanOverlay()) {
        return vulkanOverlay->present();
    }
#endif
    return PresentedFrame();
}

void DisplayContentsHandlerForSkia::setNativeGraphicsContext(void* device, void* sceneTexture,
                                                             uint32_t width, uint32_t height) {
    // The display backend's native-graphics-context hook: the ANGLE-over-
    // D3D11 overlay (WindowWin32) and the Metal overlay (WindowCocoa) adopt
    // one; every other overlay renders without a native context and the hook
    // is a no-op.
#if defined(PURIST_SKIA_ANGLE)
    if (auto* angleOverlay = skiaOverlay->asANGLEOverlay()) {
        angleOverlay->setNativeSceneTexture(
            static_cast<ID3D11Device*>(device),
            static_cast<ID3D11Texture2D*>(sceneTexture),
            width, height);
    }
#elif defined(PURIST_SKIA_METAL)
    // The WindowCocoa backend's hook: the Metal overlay adopts the
    // id<MTLDevice> + the NSView (it derives its CAMetalLayer + NSWindow
    // from there in its own GAME-thread init — the Metal stack is built
    // there, never here; see SkiaMetalOverlay::init).
    if (auto* metalOverlay = skiaOverlay->asMetalOverlay()) {
        metalOverlay->setNativeSceneView(device, sceneTexture, width, height);
    }
#else
    (void)device; (void)sceneTexture; (void)width; (void)height;
#endif
}

}
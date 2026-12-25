#include <purist/graphics/skia/DisplayContentsSkia.h>
#include <purist/graphics/TargetSurface.h>
#include <purist/graphics/Display.h>
#include <purist/graphics/Mode.h>

#include "SkiaRasterOverlay.h"
#include "SkiaEGLOverlay.h"
#ifdef PURIST_SKIA_VULKAN
#include "SkiaVulkanOverlay.h"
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

void DisplayContentsHandlerForSkia::drawIntoBuffer(std::shared_ptr<Display> display, std::shared_ptr<TargetSurface> target) {
    int tw = target->getWidth(), th = target->getHeight();

    bool refreshed;
#ifdef PURIST_SKIA_VULKAN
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
#else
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

}
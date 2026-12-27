#include "SkiaRasterOverlay.h"

#include <include/core/SkSurface.h>

// The raster overlay is a pure CPU path (SkSurfaces::WrapPixels over the
// caller's pixels) — it drives no GL context, so it must not pull in
// <GLES2/gl2.h> (which does not exist on macOS, where the only backend is
// Metal). The include was vestigial: nothing here references a GL symbol.

#include <string>
#include <iostream>

namespace purist::graphics::skia {

SkiaRasterOverlay::~SkiaRasterOverlay() {
    sSurface = nullptr;
    sContext = nullptr;
}

const sk_sp<SkSurface> SkiaRasterOverlay::getSkiaSurface() const {
    return sSurface;
}

const sk_sp<GrDirectContext> SkiaRasterOverlay::getSkiaContext() const {
    return nullptr;
}

bool SkiaRasterOverlay::updateBuffer(uint32_t w, uint32_t h, void* pixels) {
    // The surface updates each frame, but for a raster backend 
    // it doesn't look like a serious performance issue.

    bool refreshed = sSurface == nullptr || sSurface->width() != w || sSurface->height() != h;

    SkImageInfo imageInfo = SkImageInfo::MakeN32Premul(w, h);
    size_t rowBytes = imageInfo.minRowBytes();

    sSurface = SkSurfaces::WrapPixels(imageInfo, pixels, rowBytes);

    if (sSurface == nullptr) {
        throw std::runtime_error("Can not create Skia surface.");
    }

    return refreshed;
}

}
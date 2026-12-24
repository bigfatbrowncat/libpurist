/*
 * The macOS Metal render context stub.
 *
 * Metal rendering isn't implemented on macOS yet. The planned implementation
 * will own the MTLDevice, the MTLCommandQueue and the per-surface render
 * pass descriptors.
 */
#pragma once

#include <purist/graphics/RenderContext.h>

namespace purist::graphics {

class MetalRenderContext : public RenderContext {
public:
    MetalRenderContext();
    virtual ~MetalRenderContext();

    GraphicsBackend getBackend() const override;
};

}
#include "MetalRenderContext.h"

#include <stdexcept>

namespace purist::graphics {

// Metal rendering isn't implemented on macOS yet.
MetalRenderContext::MetalRenderContext() {
    // Planned: create the default MTLDevice (MTLCreateSystemDefaultDevice)
    // and the shared MTLCommandQueue.
    throw std::logic_error("Metal render context isn't implemented on macOS yet");
}

MetalRenderContext::~MetalRenderContext() {
}

GraphicsBackend MetalRenderContext::getBackend() const {
    return GraphicsBackend::Metal;
}

}
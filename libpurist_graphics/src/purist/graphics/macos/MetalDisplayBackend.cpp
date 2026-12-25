#include "MetalDisplayBackend.h"

#include <purist/graphics/VisualProvider.h>

#include <stdexcept>

namespace purist::graphics {

// The WindowCocoa display backend isn't implemented yet.
MetalDisplayBackend::MetalDisplayBackend() {
    // Planned: enumerate the screens (NSScreen.screens), create one NSWindow
    // + CAMetalLayer per screen and read their modes.
    throw std::logic_error("The WindowCocoa display backend isn't implemented yet");
}

MetalDisplayBackend::~MetalDisplayBackend() {
}

DisplayPlatform MetalDisplayBackend::getPlatform() const {
    return DisplayPlatform::WindowCocoa;
}

GraphicsBackend MetalDisplayBackend::getBackend() const {
    return GraphicsBackend::Metal;
}

std::vector<std::shared_ptr<Display>> MetalDisplayBackend::getDisplays() const {
    throw std::logic_error("The WindowCocoa display backend isn't implemented yet");
}

std::vector<EventHandle> MetalDisplayBackend::getEventHandles() {
    throw std::logic_error("The WindowCocoa display backend isn't implemented yet");
}

void MetalDisplayBackend::processFd(std::vector<EventHandle>::iterator& iter) {
    throw std::logic_error("The WindowCocoa display backend isn't implemented yet");
}

void MetalDisplayBackend::updateHardware() {
    throw std::logic_error("The WindowCocoa display backend isn't implemented yet");
}

std::shared_ptr<DeviceClassProvider> createVisualProvider(std::shared_ptr<DisplayContentsHandler> displayContentsHandler, GraphicsBackend backend, DisplayPlatform platform, std::shared_ptr<purist::input::KeyboardHandler> keyboardHandler) {
    // The WindowCocoa display backend isn't implemented yet.
    (void)platform;
    (void)keyboardHandler;
    throw std::logic_error("The WindowCocoa display backend isn't implemented yet");
}

}
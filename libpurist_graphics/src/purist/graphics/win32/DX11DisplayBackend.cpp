#include "DX11DisplayBackend.h"

#include <purist/graphics/VisualProvider.h>

#include <stdexcept>

namespace purist::graphics {

// The WindowWin32 display backend isn't implemented yet.
DX11DisplayBackend::DX11DisplayBackend() {
    // Planned: enumerate the monitors (EnumDisplayMonitors), create one
    // window + DXGI swap chain per monitor and read their modes.
    throw std::logic_error("The WindowWin32 display backend isn't implemented yet");
}

DX11DisplayBackend::~DX11DisplayBackend() {
}

DisplayPlatform DX11DisplayBackend::getPlatform() const {
    return DisplayPlatform::WindowWin32;
}

GraphicsBackend DX11DisplayBackend::getBackend() const {
    return GraphicsBackend::D3D11;
}

std::vector<std::shared_ptr<Display>> DX11DisplayBackend::getDisplays() const {
    throw std::logic_error("The WindowWin32 display backend isn't implemented yet");
}

std::vector<EventHandle> DX11DisplayBackend::getEventHandles() {
    throw std::logic_error("The WindowWin32 display backend isn't implemented yet");
}

void DX11DisplayBackend::processFd(std::vector<EventHandle>::iterator& iter) {
    throw std::logic_error("The WindowWin32 display backend isn't implemented yet");
}

void DX11DisplayBackend::updateHardware() {
    throw std::logic_error("The WindowWin32 display backend isn't implemented yet");
}

std::shared_ptr<DeviceClassProvider> createVisualProvider(std::shared_ptr<DisplayContentsHandler> displayContentsHandler, GraphicsBackend backend, DisplayPlatform platform, std::shared_ptr<purist::input::KeyboardHandler> keyboardHandler) {
    // The WindowWin32 display backend isn't implemented yet.
    (void)platform;
    (void)keyboardHandler;
    throw std::logic_error("The WindowWin32 display backend isn't implemented yet");
}

}
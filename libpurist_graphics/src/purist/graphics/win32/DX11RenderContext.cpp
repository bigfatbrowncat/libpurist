#include "DX11RenderContext.h"

#include <stdexcept>

namespace purist::graphics {

// DX11 rendering isn't implemented on Win32 yet.
DX11RenderContext::DX11RenderContext() {
    // Planned: create the D3D11 device (D3D11CreateDevice) and the device
    // context used for all the rendering.
    throw std::logic_error("DX11 render context isn't implemented on Win32 yet");
}

DX11RenderContext::~DX11RenderContext() {
}

GraphicsBackend DX11RenderContext::getBackend() const {
    return GraphicsBackend::D3D11;
}

}
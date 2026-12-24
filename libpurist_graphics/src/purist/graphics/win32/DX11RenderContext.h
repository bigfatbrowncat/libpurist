/*
 * The Win32 DX11 render context stub.
 *
 * DX11 rendering isn't implemented on Win32 yet. The planned implementation
 * will own the ID3D11Device, ID3D11DeviceContext and the swap chain's
 * rendering target (IDXGISwapChain3).
 */
#pragma once

#include <purist/graphics/RenderContext.h>

namespace purist::graphics {

class DX11RenderContext : public RenderContext {
public:
    DX11RenderContext();
    virtual ~DX11RenderContext();

    GraphicsBackend getBackend() const override;
};

}
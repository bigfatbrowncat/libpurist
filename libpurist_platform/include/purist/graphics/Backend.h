#pragma once

namespace purist::graphics {

/*
 * The graphics backend used for rendering and presentation.
 *
 * Raster, GLES2 and Vulkan are implemented (on Linux); D3D11 (Win32) and
 * Metal (macOS) are planned.
 */
enum class GraphicsBackend {
    Raster,   // CPU-rendered into a mappable buffer (Linux dumb buffers)
    GLES2,    // OpenGL ES 2.0 through EGL/GBM (Linux)
    Vulkan,   // Vulkan (Linux): headless Ganesh rendering into an offscreen
              // scene image, presented as a dma-buf (WindowGTK4)
    D3D11,    // Direct3D 11 (Win32) — isn't implemented on Win32 yet
    Metal,    // Metal (macOS) — isn't implemented on macOS yet
};

}
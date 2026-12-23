#pragma once

#include <purist/Platform.h>
#include <purist/graphics/Backend.h>
#include <purist/graphics/DisplayPlatform.h>
#include <purist/graphics/DisplayContentsHandler.h>

#include <memory>

namespace purist::graphics {

/*
 * Creates the display backend of the given platform (a DRM/KMS card for
 * BareKMSDRM on Linux; a GTK4 window for WindowGTK4; an NSWindow for
 * WindowCocoa on macOS; an HWND for WindowWin32 on Windows) as a device
 * class provider.
 *
 * The backend must support the given graphics backend: BareKMSDRM and
 * WindowGTK4 support Raster and GLES2, WindowWin32 supports D3D11 and
 * WindowCocoa supports Metal. Unsupported combinations throw
 * std::logic_error.
 */
std::shared_ptr<DeviceClassProvider> createVisualProvider(
    std::shared_ptr<DisplayContentsHandler> displayContentsHandler, GraphicsBackend backend, DisplayPlatform platform);

}

//__attribute__((visibility("default")))
//extern "C" void * gbmint_get_backend(const void * gbm_core);
#pragma once

#include <purist/Platform.h>
#include <purist/graphics/Backend.h>
#include <purist/graphics/DisplayPlatform.h>
#include <purist/graphics/DisplayContentsHandler.h>

#include <memory>

namespace purist::input {
class KeyboardHandler;
}

namespace purist::graphics {

/*
 * Creates the display backend of the given platform (a DRM/KMS card for
 * BareKMSDRM on Linux; a GTK4 window for WindowGTK4; an NSWindow for
 * WindowCocoa on macOS; an HWND for WindowWin32 on Windows) as a device
 * class provider.
 *
 * The backend must support the given graphics backend: BareKMSDRM supports
 * Raster and GLES2, WindowGTK4 supports Vulkan (the scene is rendered
 * offscreen and presented as a dma-buf in the window's GL area),
 * WindowWin32 will support D3D11 and WindowCocoa Metal. Unsupported
 * combinations throw std::logic_error.
 *
 * keyboardHandler (optional, default nullptr): the input handler the backend
 * delivers key events to. The WindowGTK4 backend forwards the window's GDK
 * key events to it (its keyvals are xkb keysyms); the BareKMSDRM backend
 * ignores it — there the keys come from the evdev Keyboards input provider
 * (createInputProvider). Pass nullptr for no keyboard input.
 */
std::shared_ptr<DeviceClassProvider> createVisualProvider(
    std::shared_ptr<DisplayContentsHandler> displayContentsHandler, GraphicsBackend backend, DisplayPlatform platform,
    std::shared_ptr<purist::input::KeyboardHandler> keyboardHandler = nullptr);

}

//__attribute__((visibility("default")))
//extern "C" void * gbmint_get_backend(const void * gbm_core);
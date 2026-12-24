/*
 * The Win32 keyboards provider stub.
 *
 * Win32 keyboard input isn't implemented yet. The planned implementation
 * uses Raw Input (or WM_KEYDOWN/WM_CHAR window messages) for the raw codes
 * (scan codes) and ToUnicodeEx for the layout-translated codes.
 */

#include <purist/input/InputProvider.h>

#include <stdexcept>

namespace purist::input {

std::shared_ptr<DeviceClassProvider> createInputProvider(std::shared_ptr<KeyboardHandler> keyboardHandler) {
    // Win32 keyboard input isn't implemented yet.
    throw std::logic_error("Win32 keyboard input isn't implemented yet");
}

}
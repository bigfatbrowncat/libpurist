/*
 * The macOS keyboards provider stub.
 *
 * macOS keyboard input isn't implemented yet. The planned implementation
 * uses NSEvent keyDown/keyUp events for the raw codes (kVK_* virtual key
 * codes) and TIS/UCKeyTranslate for the layout-translated codes.
 */

#include <purist/input/InputProvider.h>

#include <stdexcept>

namespace purist::input {

std::shared_ptr<DeviceClassProvider> createInputProvider(std::shared_ptr<KeyboardHandler> keyboardHandler) {
    // macOS keyboard input isn't implemented yet.
    throw std::logic_error("macOS keyboard input isn't implemented yet");
}

}
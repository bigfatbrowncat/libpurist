#pragma once

#include <purist/Platform.h>

#include <cstdint>

namespace purist::input {

/*
 * Platform-neutral key code types.
 *
 * LayoutCode is the layout-translated key code:
 *   - Linux: the xkb-translated symbol (xkb_keysym_t value; NoSymbol/0 for
 *     keys xkb has no mapping for, e.g. gamepad buttons)
 *   - Win32 (planned): the virtual-key code or the Unicode character from
 *     ToUnicodeEx
 *   - macOS (planned): the Unicode character from TIS/UCKeyTranslate
 *
 * RawCode is the raw hardware key code:
 *   - Linux: the raw evdev code (ev.code) before xkb translation
 *   - Win32 (planned): the scan code
 *   - macOS (planned): the kVK_* virtual key code
 */
using LayoutCode = uint32_t;
using RawCode = uint16_t;

struct Modifiers {
    bool ctrl = false;
    bool alt = false;
    bool shift = false;

};

struct Leds {
    bool numLock = false;
    bool capsLock = false;
    bool scrollLock = false;
};

/*
 * The keyboard that generated an event, passed to the KeyboardHandler
 * callbacks as an opaque handle (a handler may use it to tell the devices
 * apart or to query device-specific state).
 *
 * The base is platform-neutral and carries no state: the evdev implementation
 * on Linux (libpurist_input) derives from it and adds the device specifics,
 * and the WindowGTK4 display backend forwards GDK key events through its own
 * instance. Handlers that don't care about the device can ignore the
 * parameter.
 */
class Keyboard {
public:
    virtual ~Keyboard() = default;
};

class KeyboardHandler {
public:
    virtual void onCharacter(Keyboard& kbd, char32_t charCode, Modifiers mods, Leds leds) { }
    // rawCode is the raw hardware code (ev.code on Linux) before layout
    // translation; layoutCode is the layout-translated symbol (NoSymbol/0 for
    // keys that have no mapping, e.g. gamepad buttons).
    virtual void onKeyPress(Keyboard& kbd, LayoutCode layoutCode, RawCode rawCode, Modifiers mods, Leds leds, bool repeat) { }
    virtual void onKeyRelease(Keyboard& kbd, LayoutCode layoutCode, RawCode rawCode, Modifiers mods, Leds leds) { }
};

}
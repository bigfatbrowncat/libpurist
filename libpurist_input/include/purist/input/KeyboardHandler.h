#pragma once

#include <purist/Platform.h>

#include <cstdint>

namespace purist::input {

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

class Keyboard;

class KeyboardHandler {
public:
    virtual void onCharacter(Keyboard& kbd, char32_t charCode, Modifiers mods, Leds leds) { }
    // keycode is the raw evdev code (ev.code) before xkb translation; keysym
    // is the xkb-translated symbol (NoSymbol/0 for keys xkb has no mapping
    // for, e.g. gamepad buttons).
    virtual void onKeyPress(Keyboard& kbd, uint32_t keysym, uint16_t keycode, Modifiers mods, Leds leds, bool repeat) { }
    virtual void onKeyRelease(Keyboard& kbd, uint32_t keysym, uint16_t keycode, Modifiers mods, Leds leds) { }
};

}

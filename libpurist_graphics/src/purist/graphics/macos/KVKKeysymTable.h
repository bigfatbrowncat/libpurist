#pragma once

// ============================================================================
//  macOS kVK_* -> xkb keysym translation table (US layout, shift aware).
//  ---------------------------------------------------------------------------
//  The libpurist key-delivery code space is UNIFIED on the xkb keysym: every
//  display backend delivers layoutCode = an xkb keysym (xkbcommon's
//  xkb_keysym_t values), so one keyboard map (TetrisKeyboard in main.cpp)
//  serves GTK4, BareKMSDRM, Win32 and macOS alike. This header is the Cocoa
//  adapter's table: it translates the kVK_* hardware key code (the NSEvent
//  keyCode, the values of HIToolbox/Events.h) to the keysym an xkb us(1)
//  layout would produce for the same physical key — the unshifted (base)
//  level and the shift level — so the backend delivers exactly what the Linux
//  backends deliver (xkb_state_key_get_one_sym() and GDK's keyval are both
//  shift-aware: shift+a yields 'A' (0x41), not 'a').
//
//  Keysym values are the xkbcommon ones (xkbcommon-keysyms.h); the printable
//  ASCII keysyms are simply their Unicode code points. The kVK_* names and
//  values are the HIToolbox/Events.h constants (redefined here as an enum —
//  WindowCocoa.mm must not pull in Carbon for a handful of integers).
//
//  Coverage: the whole kVK_* space that has a meaningful keysym equivalent —
//  the US-layout typewriter block (letters, digits, punctuation, both shift
//  levels), Return/Tab/Space/Delete/Escape, the arrow + navigation cluster,
//  the function keys F1-F20, the keypad, the modifiers (left/right) and the
//  volume keys. Codes with no keysym equivalent are listed as unmapped at the
//  bottom.
//
//  CapsLock: NSEvent does not expose the caps state, so the table ignores it
//  (like xkb, caps only affects letters — a caps-locked 'a' arrives as keyCode
//  0x00 without the shift flag and is delivered as 'a'; the game maps lowercase
//  letters, so gameplay is unaffected either way).
//
//  Multimedia keyboards: on Apple's function-row multimedia keys (brightness,
//  mission control, ...) NSEvent delivers the F-key codes below — the OS layer
//  interprets them; with "Use F1, F2, etc. as standard function keys" enabled
//  in System Settings the pure F-key codes arrive.
// ============================================================================

#include <cstddef>
#include <cstdint>

namespace purist::graphics::macos {

// The kVK_* hardware key codes (HIToolbox/Events.h values).
enum KVK {
    kVK_ANSI_A                    = 0x00,
    kVK_ANSI_S                    = 0x01,
    kVK_ANSI_D                    = 0x02,
    kVK_ANSI_F                    = 0x03,
    kVK_ANSI_H                    = 0x04,
    kVK_ANSI_G                    = 0x05,
    kVK_ANSI_Z                    = 0x06,
    kVK_ANSI_X                    = 0x07,
    kVK_ANSI_C                    = 0x08,
    kVK_ANSI_V                    = 0x09,
    kVK_ISO_Section               = 0x0A,
    kVK_ANSI_B                    = 0x0B,
    kVK_ANSI_Q                    = 0x0C,
    kVK_ANSI_W                    = 0x0D,
    kVK_ANSI_E                    = 0x0E,
    kVK_ANSI_R                    = 0x0F,
    kVK_ANSI_Y                    = 0x10,
    kVK_ANSI_T                    = 0x11,
    kVK_ANSI_1                    = 0x12,
    kVK_ANSI_2                    = 0x13,
    kVK_ANSI_3                    = 0x14,
    kVK_ANSI_4                    = 0x15,
    kVK_ANSI_6                    = 0x16,
    kVK_ANSI_5                    = 0x17,
    kVK_ANSI_Equal                = 0x18,
    kVK_ANSI_9                    = 0x19,
    kVK_ANSI_7                    = 0x1A,
    kVK_ANSI_Minus                = 0x1B,
    kVK_ANSI_8                    = 0x1C,
    kVK_ANSI_0                    = 0x1D,
    kVK_ANSI_RightBracket         = 0x1E,
    kVK_ANSI_O                    = 0x1F,
    kVK_ANSI_U                    = 0x20,
    kVK_ANSI_LeftBracket          = 0x21,
    kVK_ANSI_I                    = 0x22,
    kVK_ANSI_P                    = 0x23,
    kVK_Return                    = 0x24,
    kVK_ANSI_L                    = 0x25,
    kVK_ANSI_J                    = 0x26,
    kVK_ANSI_Quote                = 0x27,
    kVK_ANSI_K                    = 0x28,
    kVK_ANSI_Semicolon            = 0x29,
    kVK_ANSI_Backslash            = 0x2A,
    kVK_ANSI_Comma                = 0x2B,
    kVK_ANSI_Slash                = 0x2C,
    kVK_ANSI_N                    = 0x2D,
    kVK_ANSI_M                    = 0x2E,
    kVK_ANSI_Period               = 0x2F,
    kVK_Tab                       = 0x30,
    kVK_Space                     = 0x31,
    kVK_ANSI_Grave                = 0x32,
    kVK_Delete                    = 0x33,  // Backspace on Apple keyboards
    kVK_Escape                    = 0x35,
    kVK_RightCommand              = 0x36,
    kVK_Command                   = 0x37,
    kVK_Shift                     = 0x38,
    kVK_CapsLock                  = 0x39,
    kVK_Option                    = 0x3A,
    kVK_Control                   = 0x3B,
    kVK_RightShift                = 0x3C,
    kVK_RightOption               = 0x3D,
    kVK_RightControl              = 0x3E,
    kVK_Function                  = 0x3F,
    kVK_F17                       = 0x40,
    kVK_ANSI_KeypadDecimal        = 0x41,
    kVK_ANSI_KeypadMultiply       = 0x43,
    kVK_ANSI_KeypadPlus           = 0x45,
    kVK_ANSI_KeypadClear          = 0x47,
    kVK_VolumeUp                  = 0x48,
    kVK_VolumeDown                = 0x49,
    kVK_Mute                      = 0x4A,
    kVK_ANSI_KeypadDivide         = 0x4B,
    kVK_ANSI_KeypadEnter          = 0x4C,
    kVK_ANSI_KeypadMinus          = 0x4E,
    kVK_F18                       = 0x4F,
    kVK_F19                       = 0x50,
    kVK_ANSI_KeypadEquals         = 0x51,
    kVK_ANSI_Keypad0              = 0x52,
    kVK_ANSI_Keypad1              = 0x53,
    kVK_ANSI_Keypad2              = 0x54,
    kVK_ANSI_Keypad3              = 0x55,
    kVK_ANSI_Keypad4              = 0x56,
    kVK_ANSI_Keypad5              = 0x57,
    kVK_ANSI_Keypad6              = 0x58,
    kVK_ANSI_Keypad7              = 0x59,
    kVK_F20                       = 0x5A,
    kVK_ANSI_Keypad8              = 0x5B,
    kVK_ANSI_Keypad9              = 0x5C,
    kVK_F5                        = 0x60,
    kVK_F6                        = 0x61,
    kVK_F7                        = 0x62,
    kVK_F3                        = 0x63,
    kVK_F8                        = 0x64,
    kVK_F9                        = 0x65,
    kVK_F11                       = 0x67,
    kVK_F13                       = 0x69,
    kVK_F16                       = 0x6A,
    kVK_F14                       = 0x6B,
    kVK_F10                       = 0x6D,
    kVK_F12                       = 0x6F,
    kVK_F15                       = 0x71,
    kVK_Help                      = 0x72,
    kVK_Home                      = 0x73,
    kVK_PageUp                    = 0x74,
    kVK_ForwardDelete             = 0x75,
    kVK_F4                        = 0x76,
    kVK_End                       = 0x77,
    kVK_F2                        = 0x78,
    kVK_PageDown                  = 0x79,
    kVK_F1                        = 0x7A,
    kVK_LeftArrow                 = 0x7B,
    kVK_RightArrow                = 0x7C,
    kVK_DownArrow                 = 0x7D,
    kVK_UpArrow                   = 0x7E,
};

// One table row: a kVK_* code and its two xkb keysyms. Keys without a shift
// level repeat the base keysym in `shifted`.
struct KVKKeysym {
    uint32_t code;     // the kVK_* code (HIToolbox/Events.h)
    uint32_t keysym;   // xkb keysym, unshifted (base level)
    uint32_t shifted;  // xkb keysym with Shift held (shift level)
};

// Sorted by code (ascending) — kvkToKeysym() binary-searches it.
static const KVKKeysym kKVKKeysyms[] = {
    // -- the US-layout typewriter block (letters, digits, punctuation) ---------
    { kVK_ANSI_A,           0x61,   0x41   }, // a / A
    { kVK_ANSI_S,           0x73,   0x53   }, // s / S
    { kVK_ANSI_D,           0x64,   0x44   }, // d / D
    { kVK_ANSI_F,           0x66,   0x46   }, // f / F
    { kVK_ANSI_H,           0x68,   0x48   }, // h / H
    { kVK_ANSI_G,           0x67,   0x47   }, // g / G
    { kVK_ANSI_Z,           0x7a,   0x5a   }, // z / Z
    { kVK_ANSI_X,           0x78,   0x58   }, // x / X
    { kVK_ANSI_C,           0x63,   0x43   }, // c / C
    { kVK_ANSI_V,           0x76,   0x56   }, // v / V
    { kVK_ISO_Section,      0x3c,   0x3e   }, // < / > (the ISO extra key, <>|)
    { kVK_ANSI_B,           0x62,   0x42   }, // b / B
    { kVK_ANSI_Q,           0x71,   0x51   }, // q / Q
    { kVK_ANSI_W,           0x77,   0x57   }, // w / W
    { kVK_ANSI_E,           0x65,   0x45   }, // e / E
    { kVK_ANSI_R,           0x72,   0x52   }, // r / R
    { kVK_ANSI_Y,           0x79,   0x59   }, // y / Y
    { kVK_ANSI_T,           0x74,   0x54   }, // t / T
    { kVK_ANSI_1,           0x31,   0x21   }, // 1 / !
    { kVK_ANSI_2,           0x32,   0x40   }, // 2 / @
    { kVK_ANSI_3,           0x33,   0x23   }, // 3 / #
    { kVK_ANSI_4,           0x34,   0x24   }, // 4 / $
    { kVK_ANSI_6,           0x36,   0x5e   }, // 6 / ^ (asciicircum)
    { kVK_ANSI_5,           0x35,   0x25   }, // 5 / %
    { kVK_ANSI_Equal,       0x3d,   0x2b   }, // = / +
    { kVK_ANSI_9,           0x39,   0x28   }, // 9 / (
    { kVK_ANSI_7,           0x37,   0x26   }, // 7 / &
    { kVK_ANSI_Minus,       0x2d,   0x5f   }, // - / _ (underscore)
    { kVK_ANSI_8,           0x38,   0x2a   }, // 8 / *
    { kVK_ANSI_0,           0x30,   0x29   }, // 0 / )
    { kVK_ANSI_RightBracket, 0x5d,  0x7d   }, // ] (bracketright) / } (braceright)
    { kVK_ANSI_O,           0x6f,   0x4f   }, // o / O
    { kVK_ANSI_U,           0x75,   0x55   }, // u / U
    { kVK_ANSI_LeftBracket, 0x5b,   0x7b   }, // [ (bracketleft) / { (braceleft)
    { kVK_ANSI_I,           0x69,   0x49   }, // i / I
    { kVK_ANSI_P,           0x70,   0x50   }, // p / P
    { kVK_Return,           0xff0d, 0xff0d }, // Return
    { kVK_ANSI_L,           0x6c,   0x4c   }, // l / L
    { kVK_ANSI_J,           0x6a,   0x4a   }, // j / J
    { kVK_ANSI_Quote,       0x27,   0x22   }, // ' (apostrophe) / " (quotedbl)
    { kVK_ANSI_K,           0x6b,   0x4b   }, // k / K
    { kVK_ANSI_Semicolon,   0x3b,   0x3a   }, // ; / :
    { kVK_ANSI_Backslash,   0x5c,   0x7c   }, // \ (backslash) / | (bar)
    { kVK_ANSI_Comma,       0x2c,   0x3c   }, // , / <
    { kVK_ANSI_Slash,       0x2f,   0x3f   }, // / / ?
    { kVK_ANSI_N,           0x6e,   0x4e   }, // n / N
    { kVK_ANSI_M,           0x6d,   0x4d   }, // m / M
    { kVK_ANSI_Period,      0x2e,   0x3e   }, // . / >
    { kVK_Tab,              0xff09, 0xfe20 }, // Tab / ISO_Left_Tab (shift+Tab)
    { kVK_Space,            0x20,   0x20   }, // space
    { kVK_ANSI_Grave,       0x60,   0x7e   }, // ` (grave) / ~ (asciitilde)
    { kVK_Delete,           0xff08, 0xff08 }, // BackSpace (Apple's "delete")
    { kVK_Escape,           0xff1b, 0xff1b }, // Escape
    // -- modifiers (left/right) ---------------------------------------------------
    { kVK_RightCommand,     0xffec, 0xffec }, // Super_R
    { kVK_Command,          0xffeb, 0xffeb }, // Super_L
    { kVK_Shift,            0xffe1, 0xffe1 }, // Shift_L
    { kVK_CapsLock,         0xffe5, 0xffe5 }, // Caps_Lock
    { kVK_Option,           0xffe9, 0xffe9 }, // Alt_L
    { kVK_Control,          0xffe3, 0xffe3 }, // Control_L
    { kVK_RightShift,       0xffe2, 0xffe2 }, // Shift_R
    { kVK_RightOption,      0xffea, 0xffea }, // Alt_R
    { kVK_RightControl,     0xffe4, 0xffe4 }, // Control_R
    // kVK_Function (0x3F, the Fn key) is deliberately NOT in the table: no
    // keysym equivalent.
    // -- function keys ---------------------------------------------------------------
    { kVK_F17,              0xffce, 0xffce },
    { kVK_ANSI_KeypadDecimal, 0xffae, 0xffae }, // KP_Decimal
    { kVK_ANSI_KeypadMultiply, 0xffaa, 0xffaa }, // KP_Multiply
    { kVK_ANSI_KeypadPlus,  0xffab, 0xffab }, // KP_Add
    { kVK_ANSI_KeypadClear, 0xff0b, 0xff0b }, // Clear
    { kVK_VolumeUp,         0x1008ff13, 0x1008ff13 }, // XF86AudioRaiseVolume
    { kVK_VolumeDown,       0x1008ff11, 0x1008ff11 }, // XF86AudioLowerVolume
    { kVK_Mute,             0x1008ff12, 0x1008ff12 }, // XF86AudioMute
    { kVK_ANSI_KeypadDivide, 0xffaf, 0xffaf }, // KP_Divide
    { kVK_ANSI_KeypadEnter, 0xff8d, 0xff8d }, // KP_Enter
    { kVK_ANSI_KeypadMinus, 0xffad, 0xffad }, // KP_Subtract
    { kVK_F18,              0xffcf, 0xffcf },
    { kVK_F19,              0xffd0, 0xffd0 },
    // kVK_ANSI_KeypadEquals (0x51) is deliberately NOT in the table: xkb has
    // no KP_Equal keysym.
    { kVK_ANSI_Keypad0,     0xffb0, 0xffb0 },
    { kVK_ANSI_Keypad1,     0xffb1, 0xffb1 },
    { kVK_ANSI_Keypad2,     0xffb2, 0xffb2 },
    { kVK_ANSI_Keypad3,     0xffb3, 0xffb3 },
    { kVK_ANSI_Keypad4,     0xffb4, 0xffb4 },
    { kVK_ANSI_Keypad5,     0xffb5, 0xffb5 },
    { kVK_ANSI_Keypad6,     0xffb6, 0xffb6 },
    { kVK_ANSI_Keypad7,     0xffb7, 0xffb7 },
    { kVK_F20,              0xffd1, 0xffd1 },
    { kVK_ANSI_Keypad8,     0xffb8, 0xffb8 },
    { kVK_ANSI_Keypad9,     0xffb9, 0xffb9 },
    { kVK_F5,               0xffc2, 0xffc2 },
    { kVK_F6,               0xffc3, 0xffc3 },
    { kVK_F7,               0xffc4, 0xffc4 },
    { kVK_F3,               0xffc0, 0xffc0 },
    { kVK_F8,               0xffc5, 0xffc5 },
    { kVK_F9,               0xffc6, 0xffc6 },
    { kVK_F11,              0xffc8, 0xffc8 },
    { kVK_F13,              0xffca, 0xffca },
    { kVK_F16,              0xffcd, 0xffcd },
    { kVK_F14,              0xffcb, 0xffcb },
    { kVK_F10,              0xffc7, 0xffc7 },
    { kVK_F12,              0xffc9, 0xffc9 },
    { kVK_F15,              0xffcc, 0xffcc },
    // -- navigation cluster -------------------------------------------------------------
    { kVK_Help,             0xff6a, 0xff6a }, // Help
    { kVK_Home,             0xff50, 0xff50 }, // Home
    { kVK_PageUp,           0xff55, 0xff55 }, // Prior (PageUp)
    { kVK_ForwardDelete,    0xffff, 0xffff }, // Delete (the forward-delete key)
    { kVK_F4,               0xffc1, 0xffc1 },
    { kVK_End,              0xff57, 0xff57 }, // End
    { kVK_F2,               0xffbf, 0xffbf },
    { kVK_PageDown,         0xff56, 0xff56 }, // Next (PageDown)
    { kVK_F1,               0xffbe, 0xffbe },
    { kVK_LeftArrow,        0xff51, 0xff51 }, // Left
    { kVK_RightArrow,       0xff53, 0xff53 }, // Right
    { kVK_DownArrow,        0xff54, 0xff54 }, // Down
    { kVK_UpArrow,          0xff52, 0xff52 }, // Up
};

// Translate a kVK_* hardware key code to its xkb keysym (US layout, the level
// the shift state selects — the same keysym an xkb us(1) layout / a GDK
// keyval produces for the same physical key). Unmapped codes yield 0
// (NoSymbol).
//
//   code  the NSEvent keyCode (a kVK_* value)
//   shift the Shift state (from the event's modifierFlags mask)
inline uint32_t kvkToKeysym(uint32_t code, bool shift) {
    std::size_t lo = 0, hi = sizeof(kKVKKeysyms) / sizeof(kKVKKeysyms[0]);
    while (lo < hi) {
        const std::size_t mid = lo + (hi - lo) / 2;
        if (kKVKKeysyms[mid].code == code)
            return shift ? kKVKKeysyms[mid].shifted : kKVKKeysyms[mid].keysym;
        if (kKVKKeysyms[mid].code < code)
            lo = mid + 1;
        else
            hi = mid;
    }
    return 0;  // NoSymbol
}

}  // namespace purist::graphics::macos

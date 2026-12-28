#pragma once

// ============================================================================
//  Win32 VK -> xkb keysym translation table (US layout, shift/caps aware).
//  ---------------------------------------------------------------------------
//  The libpurist key-delivery code space is UNIFIED on the xkb keysym: every
//  display backend delivers layoutCode = an xkb keysym (xkbcommon's
//  xkb_keysym_t values), so one keyboard map (TetrisKeyboard in main.cpp)
//  serves GTK4, BareKMSDRM, Win32 and macOS alike. This header is the Win32
//  adapter's table: it translates a virtual-key code (winuser.h's VK_*) to
//  the keysym an xkb us(1) layout would produce for the same physical key —
//  the unshifted (base) level and the shift level — so the backend can deliver
//  exactly what the Linux backends deliver (xkb_state_key_get_one_sym() and
//  GDK's keyval are both shift/caps-aware: shift+a yields 'A' (0x41), not
//  'a').
//
//  Keysym values are the xkbcommon ones (xkbcommon-keysyms.h); the printable
//  ASCII keysyms are simply their Unicode code points. The VK names are the
//  winuser.h constants (this header is backend-internal; it includes
//  <windows.h> for self-containment).
//
//  Coverage: the whole Win32 virtual-key space that has a meaningful keysym
//  equivalent — the editing/control keys, the full US-layout typewriter block
//  (letters, digits, punctuation, both shift levels), the navigation cluster,
//  the function keys F1-F24, the keypad, the modifiers (left/right where the
//  platform distinguishes them) and the media/browser/consumer keys. Codes
//  with no keysym equivalent are listed as unmapped at the bottom.
// ============================================================================

#include <windows.h>

#include <cstddef>
#include <cstdint>

// winuser.h deliberately leaves the typewriter block's VK_* codes undefined:
// for the digit and letter keys the virtual-key code IS the (uppercase) ASCII
// code of the character the key produces on a US layout. Define the names here
// (same values as the ASCII codes) so the table below can use them alongside
// winuser.h's own VK_ names.
#ifndef VK_0
#define VK_0 0x30
#define VK_1 0x31
#define VK_2 0x32
#define VK_3 0x33
#define VK_4 0x34
#define VK_5 0x35
#define VK_6 0x36
#define VK_7 0x37
#define VK_8 0x38
#define VK_9 0x39
#define VK_A 0x41
#define VK_B 0x42
#define VK_C 0x43
#define VK_D 0x44
#define VK_E 0x45
#define VK_F 0x46
#define VK_G 0x47
#define VK_H 0x48
#define VK_I 0x49
#define VK_J 0x4a
#define VK_K 0x4b
#define VK_L 0x4c
#define VK_M 0x4d
#define VK_N 0x4e
#define VK_O 0x4f
#define VK_P 0x50
#define VK_Q 0x51
#define VK_R 0x52
#define VK_S 0x53
#define VK_T 0x54
#define VK_U 0x55
#define VK_V 0x56
#define VK_W 0x57
#define VK_X 0x58
#define VK_Y 0x59
#define VK_Z 0x5a
#endif

namespace purist::graphics::win32 {

// One table row: a virtual-key code and its two xkb keysyms. Keys without a
// shift level repeat the base keysym in `shifted`.
struct VkKeysym {
    uint32_t vk;      // the VK_* code (winuser.h)
    uint32_t keysym;  // xkb keysym, unshifted (base level)
    uint32_t shifted; // xkb keysym with Shift held (shift level)
};

// Sorted by vk (ascending) — vkToKeysym() binary-searches it.
static const VkKeysym kVkKeysyms[] = {
    // -- editing / control (0x08..0x1f) ----------------------------------------
    { VK_BACK,        0xff08, 0xff08 }, // BackSpace
    { VK_TAB,         0xff09, 0xfe20 }, // Tab / ISO_Left_Tab (shift+Tab)
    { VK_CLEAR,       0xff0b, 0xff0b }, // Clear
    { VK_RETURN,      0xff0d, 0xff0d }, // Return (the keypad Enter is the same VK)
    // VK_SHIFT (0x10) is deliberately NOT in the table: Windows sends it for
    // BOTH shift keys — vkToKeysym() resolves left/right from the scan code.
    { VK_CONTROL,     0xffe3, 0xffe3 }, // Control (fallback; the L/R VKs below
                                       // are what modern Windows sends)
    { VK_MENU,        0xffe9, 0xffe9 }, // Menu/Alt (fallback, same reason)
    { VK_PAUSE,       0xff13, 0xff13 }, // Pause
    { VK_CAPITAL,     0xffe5, 0xffe5 }, // Caps_Lock
    { VK_KANA,        0xff2e, 0xff2e }, // Kana_Shift (VK_HANGEUL/VK_HANGUL share
                                       // the code 0x15 on Korean keyboards)
    { VK_HANJA,       0xff34, 0xff34 }, // Hangul_Hanja
    { VK_ESCAPE,      0xff1b, 0xff1b }, // Escape
    { VK_CONVERT,     0xff23, 0xff23 }, // Henkan_Mode (IME convert)
    { VK_NONCONVERT,  0xff22, 0xff22 }, // Muhenkan (IME cancel)
    { VK_MODECHANGE,  0xff7e, 0xff7e }, // Mode_switch
    // -- navigation cluster (0x20..0x2f) -----------------------------------------
    { VK_SPACE,       0x20,   0x20   }, // space
    { VK_PRIOR,       0xff55, 0xff55 }, // Prior (PageUp)
    { VK_NEXT,        0xff56, 0xff56 }, // Next (PageDown)
    { VK_END,         0xff57, 0xff57 }, // End
    { VK_HOME,        0xff50, 0xff50 }, // Home
    { VK_LEFT,        0xff51, 0xff51 }, // Left
    { VK_UP,          0xff52, 0xff52 }, // Up
    { VK_RIGHT,       0xff53, 0xff53 }, // Right
    { VK_DOWN,        0xff54, 0xff54 }, // Down
    { VK_SELECT,      0xff60, 0xff60 }, // Select
    { VK_PRINT,       0xff61, 0xff61 }, // Print
    { VK_EXECUTE,     0xff62, 0xff62 }, // Execute
    { VK_INSERT,      0xff63, 0xff63 }, // Insert
    { VK_DELETE,      0xffff, 0xffff }, // Delete
    { VK_HELP,        0xff6a, 0xff6a }, // Help
    // -- the typewriter block: digits + letters (0x30..0x5a) ----------------------
    { VK_0,           0x30,   0x29   }, // 0 / )
    { VK_1,           0x31,   0x21   }, // 1 / !
    { VK_2,           0x32,   0x40   }, // 2 / @
    { VK_3,           0x33,   0x23   }, // 3 / #
    { VK_4,           0x34,   0x24   }, // 4 / $
    { VK_5,           0x35,   0x25   }, // 5 / %
    { VK_6,           0x36,   0x5e   }, // 6 / ^ (asciicircum)
    { VK_7,           0x37,   0x26   }, // 7 / &
    { VK_8,           0x38,   0x2a   }, // 8 / *
    { VK_9,           0x39,   0x28   }, // 9 / (
    { VK_A,           0x61,   0x41   }, // a / A
    { VK_B,           0x62,   0x42   }, // b / B
    { VK_C,           0x63,   0x43   }, // c / C
    { VK_D,           0x64,   0x44   }, // d / D
    { VK_E,           0x65,   0x45   }, // e / E
    { VK_F,           0x66,   0x46   }, // f / F
    { VK_G,           0x67,   0x47   }, // g / G
    { VK_H,           0x68,   0x48   }, // h / H
    { VK_I,           0x69,   0x49   }, // i / I
    { VK_J,           0x6a,   0x4a   }, // j / J
    { VK_K,           0x6b,   0x4b   }, // k / K
    { VK_L,           0x6c,   0x4c   }, // l / L
    { VK_M,           0x6d,   0x4d   }, // m / M
    { VK_N,           0x6e,   0x4e   }, // n / N
    { VK_O,           0x6f,   0x4f   }, // o / O
    { VK_P,           0x70,   0x50   }, // p / P
    { VK_Q,           0x71,   0x51   }, // q / Q
    { VK_R,           0x72,   0x52   }, // r / R
    { VK_S,           0x73,   0x53   }, // s / S
    { VK_T,           0x74,   0x54   }, // t / T
    { VK_U,           0x75,   0x55   }, // u / U
    { VK_V,           0x76,   0x56   }, // v / V
    { VK_W,           0x77,   0x57   }, // w / W
    { VK_X,           0x78,   0x58   }, // x / X
    { VK_Y,           0x79,   0x59   }, // y / Y
    { VK_Z,           0x7a,   0x5a   }, // z / Z
    // -- windows / menu / sleep (0x5b..0x5f) ---------------------------------------
    { VK_LWIN,        0xffeb, 0xffeb }, // Super_L
    { VK_RWIN,        0xffec, 0xffec }, // Super_R
    { VK_APPS,        0xff67, 0xff67 }, // Menu (the context-menu key)
    { VK_SLEEP,       0x1008ff2f, 0x1008ff2f }, // XF86Sleep
    // -- keypad (0x60..0x6f) ----------------------------------------------------------
    { VK_NUMPAD0,     0xffb0, 0xffb0 }, { VK_NUMPAD1, 0xffb1, 0xffb1 },
    { VK_NUMPAD2,     0xffb2, 0xffb2 }, { VK_NUMPAD3, 0xffb3, 0xffb3 },
    { VK_NUMPAD4,     0xffb4, 0xffb4 }, { VK_NUMPAD5, 0xffb5, 0xffb5 },
    { VK_NUMPAD6,     0xffb6, 0xffb6 }, { VK_NUMPAD7, 0xffb7, 0xffb7 },
    { VK_NUMPAD8,     0xffb8, 0xffb8 }, { VK_NUMPAD9, 0xffb9, 0xffb9 },
    { VK_MULTIPLY,    0xffaa, 0xffaa }, // KP_Multiply
    { VK_ADD,         0xffab, 0xffab }, // KP_Add
    { VK_SEPARATOR,   0xffac, 0xffac }, // KP_Separator
    { VK_SUBTRACT,    0xffad, 0xffad }, // KP_Subtract
    { VK_DECIMAL,     0xffae, 0xffae }, // KP_Decimal
    { VK_DIVIDE,      0xffaf, 0xffaf }, // KP_Divide
    // -- function keys (0x70..0x87) -----------------------------------------------------
    { VK_F1,  0xffbe, 0xffbe }, { VK_F2,  0xffbf, 0xffbf },
    { VK_F3,  0xffc0, 0xffc0 }, { VK_F4,  0xffc1, 0xffc1 },
    { VK_F5,  0xffc2, 0xffc2 }, { VK_F6,  0xffc3, 0xffc3 },
    { VK_F7,  0xffc4, 0xffc4 }, { VK_F8,  0xffc5, 0xffc5 },
    { VK_F9,  0xffc6, 0xffc6 }, { VK_F10, 0xffc7, 0xffc7 },
    { VK_F11, 0xffc8, 0xffc8 }, { VK_F12, 0xffc9, 0xffc9 },
    { VK_F13, 0xffca, 0xffca }, { VK_F14, 0xffcb, 0xffcb },
    { VK_F15, 0xffcc, 0xffcc }, { VK_F16, 0xffcd, 0xffcd },
    { VK_F17, 0xffce, 0xffce }, { VK_F18, 0xffcf, 0xffcf },
    { VK_F19, 0xffd0, 0xffd0 }, { VK_F20, 0xffd1, 0xffd1 },
    { VK_F21, 0xffd2, 0xffd2 }, { VK_F22, 0xffd3, 0xffd3 },
    { VK_F23, 0xffd4, 0xffd4 }, { VK_F24, 0xffd5, 0xffd5 },
    // -- locks (0x90, 0x91) -----------------------------------------------------------------
    { VK_NUMLOCK,     0xff7f, 0xff7f }, // Num_Lock
    { VK_SCROLL,      0xff14, 0xff14 }, // Scroll_Lock
    // -- modifiers (0xa0..0xa5; the L/R codes modern Windows sends) --------------------
    { VK_LSHIFT,      0xffe1, 0xffe1 }, // Shift_L
    { VK_RSHIFT,      0xffe2, 0xffe2 }, // Shift_R
    { VK_LCONTROL,    0xffe3, 0xffe3 }, // Control_L
    { VK_RCONTROL,    0xffe4, 0xffe4 }, // Control_R
    { VK_LMENU,       0xffe9, 0xffe9 }, // Alt_L
    { VK_RMENU,       0xffea, 0xffea }, // Alt_R
    // AltGr arrives as LCONTROL+RMENU (a separate WM_KEYDOWN pair for each);
    // there is no single VK for it.
    // -- browser / media / consumer keys (0xa6..0xb7) --------------------------------------
    { VK_BROWSER_BACK,        0x1008ff26, 0x1008ff26 }, // XF86Back
    { VK_BROWSER_FORWARD,     0x1008ff27, 0x1008ff27 }, // XF86Forward
    { VK_BROWSER_STOP,        0x1008ff28, 0x1008ff28 }, // XF86Stop
    { VK_BROWSER_REFRESH,     0x1008ff29, 0x1008ff29 }, // XF86Refresh
    { VK_BROWSER_SEARCH,      0x1008ff1b, 0x1008ff1b }, // XF86Search
    { VK_BROWSER_FAVORITES,   0x1008ff30, 0x1008ff30 }, // XF86Favorites
    { VK_BROWSER_HOME,        0x1008ff18, 0x1008ff18 }, // XF86HomePage
    { VK_VOLUME_MUTE,         0x1008ff12, 0x1008ff12 }, // XF86AudioMute
    { VK_VOLUME_DOWN,         0x1008ff11, 0x1008ff11 }, // XF86AudioLowerVolume
    { VK_VOLUME_UP,           0x1008ff13, 0x1008ff13 }, // XF86AudioRaiseVolume
    { VK_MEDIA_NEXT_TRACK,    0x1008ff17, 0x1008ff17 }, // XF86AudioNext
    { VK_MEDIA_PREV_TRACK,    0x1008ff16, 0x1008ff16 }, // XF86AudioPrev
    { VK_MEDIA_STOP,          0x1008ff15, 0x1008ff15 }, // XF86AudioStop
    // The play/pause TOGGLE key: XF86AudioPlay (the closest single keysym).
    { VK_MEDIA_PLAY_PAUSE,    0x1008ff14, 0x1008ff14 }, // XF86AudioPlay
    { VK_LAUNCH_MAIL,         0x1008ff19, 0x1008ff19 }, // XF86Mail
    { VK_LAUNCH_MEDIA_SELECT, 0x1008ff32, 0x1008ff32 }, // XF86AudioMedia
    { VK_LAUNCH_APP1,         0x1008ff41, 0x1008ff41 }, // XF86Launch1
    { VK_LAUNCH_APP2,         0x1008ff42, 0x1008ff42 }, // XF86Launch2
    // -- the US-layout punctuation (0xba..0xc0, 0xdb..0xde, 0xe2) --------------------------
    { VK_OEM_1,       0x3b,   0x3a   }, // ; / :
    { VK_OEM_PLUS,    0x3d,   0x2b   }, // = / +
    { VK_OEM_COMMA,   0x2c,   0x3c   }, // , / <
    { VK_OEM_MINUS,   0x2d,   0x5f   }, // - / _ (underscore)
    { VK_OEM_PERIOD,  0x2e,   0x3e   }, // . / >
    { VK_OEM_2,       0x2f,   0x3f   }, // / / ?
    { VK_OEM_3,       0x60,   0x7e   }, // ` (grave) / ~ (asciitilde)
    { VK_OEM_4,       0x5b,   0x7b   }, // [ (bracketleft) / { (braceleft)
    { VK_OEM_5,       0x5c,   0x7c   }, // \ (backslash) / | (bar)
    { VK_OEM_6,       0x5d,   0x7d   }, // ] (bracketright) / } (braceright)
    { VK_OEM_7,       0x27,   0x22   }, // ' (apostrophe) / " (quotedbl)
    { VK_OEM_102,     0x3c,   0x3e   }, // < / > (the ISO extra key, <>|)
};

// Translate a virtual-key code to its xkb keysym (US layout, the level the
// shift/caps state selects — the same keysym an xkb us(1) layout / a GDK
// keyval produces for the same physical key). Unmapped codes yield 0
// (NoSymbol).
//
//   vk    the WM_KEYDOWN/WM_KEYUP wParam (a VK_* code)
//   shift the Shift state (from GetKeyState(VK_SHIFT))
//   caps  the CapsLock state (from GetKeyState(VK_CAPITAL)) — like xkb, it
//         upper-cases the letters only
//   scan  the hardware scan code (MapVirtualKeyW's result): used ONLY to tell
//         the two Shift keys apart — Windows sends VK_SHIFT (0x10) for both
//         (0x2a = left, 0x36 = right)
inline uint32_t vkToKeysym(uint32_t vk, bool shift, bool caps, uint32_t scan) {
    if (vk == VK_SHIFT)
        return scan == 0x36 ? 0xffe2u /* Shift_R */ : 0xffe1u /* Shift_L */;
    std::size_t lo = 0, hi = sizeof(kVkKeysyms) / sizeof(kVkKeysyms[0]);
    while (lo < hi) {
        const std::size_t mid = lo + (hi - lo) / 2;
        if (kVkKeysyms[mid].vk == vk) {
            const VkKeysym& e = kVkKeysyms[mid];
            const bool letter = e.keysym >= 0x61 && e.keysym <= 0x7a;
            return (shift || (caps && letter)) ? e.shifted : e.keysym;
        }
        if (kVkKeysyms[mid].vk < vk)
            lo = mid + 1;
        else
            hi = mid;
    }
    return 0;  // NoSymbol
}

// VK codes deliberately NOT in the table (no keysym equivalent):
//   - the mouse buttons VK_LBUTTON..VK_RBUTTON / VK_MBUTTON / VK_XBUTTON*
//     (0x01..0x06, 0x05..): not keyboard keys;
//   - VK_JUNJA (0x17), VK_FINAL (0x18), VK_ACCEPT (0x1e): IME keys with no
//     keysym counterpart;
//   - VK_OEM_NEC_EQUAL (0x92) and the Japanese OEM block VK_OEM_FJ_*
//     (0x92..0x96), VK_OEM_RESET..VK_OEM_PA1.. (0xe9..0xf0) and the
//     VK_ICO_* multimedia-icon codes (0xe3..0xe8): locale-specific keys with
//     no portable keysym;
//   - VK_ABNT_C1 / VK_ABNT_C2 (0xc1, 0xc2): Brazilian-locale keys;
//   - VK_OEM_8 (0xdf) and VK_OEM_AX (0xe1): their meaning varies by locale.
}  // namespace purist::graphics::win32

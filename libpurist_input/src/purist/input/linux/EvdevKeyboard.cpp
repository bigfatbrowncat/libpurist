#include "EvdevKeyboard.h"
#include <asm-generic/errno-base.h>
#include <cstdio>
#include <purist/exceptions.h>

#include <linux/input.h>
#include <fcntl.h>
#include <unistd.h>

#include <stdexcept>
#include <string>
#include <codecvt>
#include <climits>
#include <cstring>

#include <iostream>
#include <xkbcommon/xkbcommon.h>
#include <xkbcommon/xkbcommon-compose.h>

#include <ctime>

namespace {
/* CLOCK_MONOTONIC ns — timestamps the evdev read-latency trace below. */
inline uint64_t mono_ns() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}
/* CLOCK_REALTIME ns — the evdev input_event timestamps are wall-clock based
 * (verified: comparing them against CLOCK_MONOTONIC underflows by ~527 years),
 * so the kernel->read lag must be measured in the same clock. */
inline uint64_t real_ns() {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}
}

namespace purist::input {

#define NLONGS(n) (((n) + LONG_BIT - 1) / LONG_BIT)

bool EvdevKeyboard::evdev_bit_is_set(const unsigned long *array, int bit)
{
    return array[bit / LONG_BIT] & (1LL << (bit % LONG_BIT));
}

bool EvdevKeyboard::is_keyboard(int fd)
{
    unsigned long evbits[NLONGS(EV_CNT)] = { 0 };

    errno = 0;
    ioctl(fd, EVIOCGBIT(0, sizeof(evbits)), evbits);
    if (errno)
        return false;

    // Any device advertising the EV_KEY event type is treated as a keyboard.
    // This matches the shell's proven gate and lets gamepad/remote buttons
    // (codes beyond KEY_MIN_INTERESTING) through; the handler receives the raw
    // evdev code and decides what to do with it.
    return evdev_bit_is_set(evbits, EV_KEY);
}

EvdevKeyboard::EvdevKeyboard(const fs::path& node) : node(node), fd(-1) { 
}


EvdevKeyboard::~EvdevKeyboard() {
    if (fd >= 0) {
        close(fd);
    }
    if (state) {
        xkb_state_unref(state);
    }
    if (compose_state) {
        xkb_compose_state_unref(compose_state);
    }
}


bool EvdevKeyboard::initializeAndProbe(xkb_keymap *keymap, xkb_compose_table *compose_table, std::shared_ptr<KeyboardHandler> keyboardHandler) { 
    //int ret;
    //char *path;

    struct xkb_state *state;
    struct xkb_compose_state *compose_state = NULL;

    //struct keyboard *kbd;

    fd = open(node.c_str(), O_NONBLOCK | O_CLOEXEC | O_RDONLY);
    if (fd < 0) {
        throw errcode_exception(-errno, std::string("Can't open ") + std::string(node));
    }

    if (!is_keyboard(fd)) {
        /* Dummy "skip this device" value. */
        //throw errcode_exception(-ENOTSUP, std::string("Not a keyboard ") + node.string());
        //goto err_fd;
        return false;
    }

    this->keyboardHandler = keyboardHandler;

    // Cleaning up the keyboard input buffer
    int bytesread;
    char buf;
    while ((bytesread = read(fd, &buf, 1)) > 0) { }

    // Grabbing the keyboard
    ioctl(fd, EVIOCGRAB, (void*)1);

    state = xkb_state_new(keymap);
    if (!state) {
        //fprintf(stderr, "Couldn't create xkb state for %s\n", path);
        throw errcode_exception(-EFAULT, std::string("Couldn't create xkb state for ") + node.string());
        //goto err_fd;
    }

    if (compose_table) {
        compose_state = xkb_compose_state_new(compose_table,
                                              XKB_COMPOSE_STATE_NO_FLAGS);
        if (!compose_state) {
            //fprintf(stderr, "Couldn't create compose state for %s\n", path);
            xkb_state_unref(state);
            throw errcode_exception(-EFAULT, std::string("Couldn't create compose state for ") + node.string());
            //ret = -EFAULT;
            //goto err_state;
        }
    }

    this->state = state;
    this->compose_state = compose_state;
    return true;

}

// Taken from https://stackoverflow.com/questions/38688417/utf-conversion-functions-in-c11
std::u32string to_utf32(const std::string &s)
{
    std::wstring_convert<std::codecvt_utf8<char32_t>, char32_t> conv;
    return conv.from_bytes(s);
}
std::string to_utf8(const std::u32string &s)
{
    std::wstring_convert<std::codecvt_utf8<char32_t>, char32_t> conv;
    return conv.to_bytes(s);
}

static void
print_rawcode(struct xkb_keymap *keymap, const char* prefix,
              xkb_keycode_t rawCode, const char *suffix) {
    const char *keyname = xkb_keymap_key_get_name(keymap, rawCode);
    if (keyname) {
        printf("%s%-4s%s", prefix, keyname, suffix);
    } else {
        printf("%s%-4d%s", prefix, rawCode, suffix);
    }
}

void EvdevKeyboard::tools_print_rawcode_state(const char *prefix,
                          struct xkb_state *state,
                          struct xkb_compose_state *compose_state,
                          xkb_keycode_t rawCode,
                          enum xkb_consumed_mode consumed_mode)
{
    struct xkb_keymap *keymap;

    xkb_keysym_t sym;
    const xkb_keysym_t *syms;
    int nsyms;
    
    const int XKB_COMPOSE_MAX_STRING_SIZE = 256;
    const int XKB_KEYSYM_NAME_MAX_SIZE = 27;

    char s[std::max(XKB_COMPOSE_MAX_STRING_SIZE, XKB_KEYSYM_NAME_MAX_SIZE)] = {0};
    xkb_layout_index_t layout;
    enum xkb_compose_status status;

    keymap = xkb_state_get_keymap(state);

    nsyms = xkb_state_key_get_syms(state, rawCode, &syms);

    if (nsyms <= 0)
        return;

    status = XKB_COMPOSE_NOTHING;
    if (compose_state)
        status = xkb_compose_state_get_status(compose_state);

    if (status == XKB_COMPOSE_COMPOSING || status == XKB_COMPOSE_CANCELLED)
        return;

    if (status == XKB_COMPOSE_COMPOSED) {
        sym = xkb_compose_state_get_one_sym(compose_state);
        syms = &sym;
        nsyms = 1;
    }
    else if (nsyms == 1) {
        sym = xkb_state_key_get_one_sym(state, rawCode);
        syms = &sym;
    }

    if (prefix)
        printf("%s", prefix);

    print_rawcode(keymap, "keycode [ ", rawCode, " ] ");

#ifdef ENABLE_PRIVATE_APIS
    if (fields & PRINT_MODMAPS) {
        print_key_modmaps(keymap, rawCode);
    }
#endif

    printf("keysyms [ ");
    for (int i = 0; i < nsyms; i++) {
        xkb_keysym_get_name(syms[i], s, sizeof(s));
        printf("%-*s ", XKB_KEYSYM_NAME_MAX_SIZE, s);
    }
    printf("] ");

    layout = xkb_state_key_get_layout(state, rawCode);
    if (/*fields & PRINT_LAYOUT*/true) {
        printf("layout [ %s (%d) ] ",
               xkb_keymap_layout_get_name(keymap, layout), layout);
    }

    printf("level [ %d ] ",
           xkb_state_key_get_level(state, rawCode, layout));

    printf("mods [ ");
    for (xkb_mod_index_t mod = 0; mod < xkb_keymap_num_mods(keymap); mod++) {
        if (xkb_state_mod_index_is_active(state, mod,
                                          XKB_STATE_MODS_EFFECTIVE) <= 0)
            continue;
        if (xkb_state_mod_index_is_consumed2(state, rawCode, mod,
                                             consumed_mode))
            printf("-%s ", xkb_keymap_mod_get_name(keymap, mod));
        else
            printf("%s ", xkb_keymap_mod_get_name(keymap, mod));
    }
    printf("] ");

    printf("leds [ ");
    for (xkb_led_index_t led = 0; led < xkb_keymap_num_leds(keymap); led++) {
        if (xkb_state_led_index_is_active(state, led) <= 0)
            continue;
        printf("%s ", xkb_keymap_led_get_name(keymap, led));
    }
    printf("] ");

    if (/*fields & PRINT_UNICODE*/ true) {
        if (status == XKB_COMPOSE_COMPOSED) {
            xkb_compose_state_get_utf8(compose_state, s, sizeof(s));
        } else {
            xkb_state_key_get_utf8(state, rawCode, s, sizeof(s));
        }

        if (*s != 0 && keyboardHandler != nullptr) {
            std::string ss = s;
            std::u32string u32s = to_utf32(s);
            auto charCode = u32s[0];
            if (charCode > 0x1F /* no Ctrl+Letter */ && 
                charCode != 0x7F /* no DEL */) {

                Modifiers mods = modifiersFromKeymap(keymap, state, rawCode, consumed_mode);
                Leds leds = ledsFromKeymap(keymap, state);

                keyboardHandler->onCharacter(*this, charCode, mods, leds);
            }
        }

        /* HACK: escape single control characters from C0 set using the
        * Unicode codepoint convention. Ideally we would like to escape
        * any non-printable character in the string.
        */
        if (!*s) {
            printf("unicode [   ] ");
        } else if (strlen(s) == 1 && (*s <= 0x1F || *s == 0x7F)) {
            printf("unicode [ U+%04hX ] ", *s);
        } else {
            printf("unicode [ %s ] ", s);
        }
    }

    printf("\n");
}

void EvdevKeyboard::tools_print_state_changes(enum xkb_state_component changed)
{
    if (changed == 0)
        return;

    printf("changed [ ");
    if (changed & XKB_STATE_LAYOUT_EFFECTIVE)
        printf("effective-layout ");
    if (changed & XKB_STATE_LAYOUT_DEPRESSED)
        printf("depressed-layout ");
    if (changed & XKB_STATE_LAYOUT_LATCHED)
        printf("latched-layout ");
    if (changed & XKB_STATE_LAYOUT_LOCKED)
        printf("locked-layout ");
    if (changed & XKB_STATE_MODS_EFFECTIVE)
        printf("effective-mods ");
    if (changed & XKB_STATE_MODS_DEPRESSED)
        printf("depressed-mods ");
    if (changed & XKB_STATE_MODS_LATCHED)
        printf("latched-mods ");
    if (changed & XKB_STATE_MODS_LOCKED)
        printf("locked-mods ");
    if (changed & XKB_STATE_LEDS)
        printf("leds ");
    printf("]\n");
}

void EvdevKeyboard::process_event(uint16_t type, uint16_t code, int32_t value, bool with_compose)
{
   
    xkb_keycode_t rawCode;
    struct xkb_keymap *keymap;
    enum xkb_state_component changed;
    enum xkb_compose_status status;

    if (type != EV_KEY)
        return;

    rawCode = evdev_offset + code;
    keymap = xkb_state_get_keymap(this->state);

    // Processing the key in sequence

    if (value == KEY_STATE_REPEAT && !xkb_keymap_key_repeats(keymap, rawCode))
        return;
    
    xkb_keysym_t layoutCode = xkb_state_key_get_one_sym(this->state, rawCode);
    if (with_compose && value != KEY_STATE_RELEASE) {
        xkb_compose_state_feed(this->compose_state, layoutCode);
    }

    if (value != KEY_STATE_RELEASE) {
        tools_print_rawcode_state(
            NULL, this->state, this->compose_state, rawCode,
            this->consumed_mode//, print_fields
        );
    }

    if (with_compose) {
        status = xkb_compose_state_get_status(this->compose_state);
        if (status == XKB_COMPOSE_CANCELLED || status == XKB_COMPOSE_COMPOSED)
            xkb_compose_state_reset(this->compose_state);
    }

    if (value == KEY_STATE_RELEASE)
        changed = xkb_state_update_key(this->state, rawCode, XKB_KEY_UP);
    else
        changed = xkb_state_update_key(this->state, rawCode, XKB_KEY_DOWN);

    if (/*report_state_changes*/true)
        tools_print_state_changes(changed);

        
    Modifiers mods = modifiersFromKeymap(keymap, state, rawCode, consumed_mode);
    Leds leds = ledsFromKeymap(keymap, state);

    if (value == KEY_STATE_REPEAT) {
        if (keyboardHandler != nullptr) {
            keyboardHandler->onKeyPress(*this, layoutCode, code, mods, leds, true);
        }
    } else if (value == KEY_STATE_PRESS) {
        if (keyboardHandler != nullptr) {
            keyboardHandler->onKeyPress(*this, layoutCode, code, mods, leds, false);
        }
    } else if (value == KEY_STATE_RELEASE) {
        if (keyboardHandler != nullptr) {
            keyboardHandler->onKeyRelease(*this, layoutCode, code, mods, leds);
        }
    } else {
        throw std::runtime_error("Impossible case");
    }

}

bool EvdevKeyboard::read_keyboard(bool with_compose)
{
    ssize_t len;
    struct input_event evs[16];

    /* No fancy error checking here. */
    while ((len = read(this->fd, &evs, sizeof(evs))) > 0) {
        const size_t nevs = len / sizeof(struct input_event);
        for (size_t i = 0; i < nevs; i++) {
            /* [T-in] trace: every evdev event carries the KERNEL's
             * CLOCK_MONOTONIC timestamp (the instant the hardware interrupt
             * raised it).  "lag" is how long the event waited between the
             * kernel and this read() — i.e. poll() wake latency + scheduler
             * delay.  "dispatch" is the xkb + handler time for the event.
             * A large lag means the event loop did not wake up promptly. */
            if (evs[i].type == EV_KEY) {
                const uint64_t now = mono_ns();
                const uint64_t now_real = real_ns();
                const uint64_t kern = (uint64_t)evs[i].time.tv_sec * 1000000000ull
                                    + (uint64_t)evs[i].time.tv_usec * 1000ull;
                const uint64_t t_dispatch = now;
                process_event(evs[i].type, evs[i].code, evs[i].value, with_compose);
                const uint64_t t_done = mono_ns();
                const int64_t lag_ns = (int64_t)(now_real - kern);
                printf("[T-in] %s code=%u val=%d lag=%.2fms dispatch=%.2fms\n",
                       node.c_str(), (unsigned)evs[i].code, (int)evs[i].value,
                       (double)lag_ns / 1e6,
                       (double)(t_done - t_dispatch) / 1e6);
                fflush(stdout);
            } else {
                process_event(evs[i].type, evs[i].code, evs[i].value, with_compose);
            }
        }
    }

    if (len < 0) {
        if (errno == ENODEV) {
            return false;
        }
        if (errno != EWOULDBLOCK) {
            throw std::runtime_error(std::string("Couldn't read: ") + strerror(errno));
        }
    }

    return true;
}



}
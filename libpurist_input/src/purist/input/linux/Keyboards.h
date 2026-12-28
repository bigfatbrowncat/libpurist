#pragma once

#include "EvdevKeyboard.h"


#include <xkbcommon/xkbcommon.h>
#include <xkbcommon/xkbcommon-compose.h>

#include <string>
#include <unordered_set>
#include <vector>

namespace purist::input {

class Keyboards : public DeviceClassProvider, private std::list<std::shared_ptr<EvdevKeyboard>> {
private:
    // Forbidding object copying
    Keyboards(const Keyboards& other) = delete;
    Keyboards& operator = (const Keyboards& other) = delete;

    xkb_context* ctx = nullptr;
    const char *keymap_path = nullptr;
    xkb_keymap *keymap = nullptr;
    xkb_compose_table *compose_table = NULL;
    bool with_compose = true;

    uint32_t keyboards_poll_counter = 0;
    uint32_t polls_between_updates = 100;

    // Device nodes (filenames under /dev/input/) that were probed and
    // rejected — no EV_KEY capability: lid switch, PC speaker, ALSA
    // jack-detection switches, a touchscreen's second node, etc. They are
    // never opened again during this run. Re-probing one costs an
    // open()+close() pair, and close() on an evdev node can block the
    // calling thread for 15-100 ms (measured on Linux 6.16.12, HZ=250: the
    // close latency is quantized in jiffies), so re-probing N rejected
    // nodes every cycle stalled the whole event loop for N x 15-100 ms —
    // the periodic ~600 ms freeze every 100 polls.
    std::unordered_set<std::string> rejected_devices;

    std::shared_ptr<input::KeyboardHandler> keyboardHandler;

    void initialize();

public:
    Keyboards(std::shared_ptr<input::KeyboardHandler> keyboardHandler);
//    int loop();
    std::vector<EventHandle> getEventHandles() override;
    void processFd(std::vector<EventHandle>::iterator& fds_iter) override;
    void updateHardware() override;
    virtual ~Keyboards();

};

}
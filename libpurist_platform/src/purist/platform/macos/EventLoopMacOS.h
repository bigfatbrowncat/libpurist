/*
 * The macOS event loop.
 *
 * macOS event handles aren't file descriptors the loop can poll (WindowCocoa
 * returns {} from getEventHandles): the NSApplication run loop is pumped
 * inside the windowed display backend's processFd (the nextEventMatchingMask
 * pump with the 16 ms frame budget + the per-pump synchronous repaint),
 * which paces the loop by blocking in the pump for the remainder of its
 * frame budget. The loop body is therefore the same iteration as
 * EventLoopWin32::run() — the poll()-less half: processFd per provider →
 * updateHardware() → the shouldQuit() check.
 */
#pragma once

#include <purist/EventLoop.h>

namespace purist {

class EventLoopMacOS : public EventLoop {
private:
    bool stopPending = false;

public:
    void run(const std::vector<std::shared_ptr<DeviceClassProvider>>& dcProviders) override;
    void stop() override;
};

}
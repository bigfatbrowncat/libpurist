/*
 * The Win32 event loop.
 *
 * Win32 event handles aren't file descriptors (purist::EventHandle is a
 * placeholder there), so the providers expose no handles: the window's
 * messages are pumped inside the windowed display backend's processFd (the
 * PeekMessageW drain + the frame pump), which paces the loop by sleeping the
 * remainder of its frame budget. The loop body is therefore the same
 * iteration as EventLoopPoll's run() minus the poll() — there is nothing to
 * poll on: processFd per provider → updateHardware() → the shouldQuit()
 * check.
 */
#pragma once

#include <purist/EventLoop.h>

namespace purist {

class EventLoopWin32 : public EventLoop {
private:
    bool stopPending = false;

public:
    void run(const std::vector<std::shared_ptr<DeviceClassProvider>>& dcProviders) override;
    void stop() override;
};

}
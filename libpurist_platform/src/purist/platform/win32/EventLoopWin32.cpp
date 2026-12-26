#include "EventLoopWin32.h"

#include <purist/Platform.h>

#include <iostream>

namespace purist {

void EventLoopWin32::run(const std::vector<std::shared_ptr<DeviceClassProvider>>& dcProviders) {

    while (!stopPending) {
        // No poll(): the Win32 providers expose no event handles (the window's
        // messages are pumped inside the display backend's processFd, which
        // paces the loop by sleeping the remainder of its frame budget). The
        // iteration is EventLoopPoll's, minus the polling half.

        // Processing every provider (the message pump + the frame pump live
        // in the windowed backend's processFd). The shared iterator consumes
        // exactly the handles getEventHandles() returned — none on Win32.
        std::vector<EventHandle> fds;
        std::vector<EventHandle>::iterator fds_iter = fds.begin();
        for (auto& dcp : dcProviders) {
            dcp->processFd(fds_iter);
        }

        // Updating the providers
        for (auto& dcp : dcProviders) {
            dcp->updateHardware();
        }

        // A provider asking to quit (e.g. the window's close button) stops
        // the loop like stop() does.
        for (auto& dcp : dcProviders) {
            if (dcp->shouldQuit()) {
                stopPending = true;
                break;
            }
        }
    }

    std::cout << "platform runloop ends." << std::endl;
}

void EventLoopWin32::stop() {
    stopPending = true;
}

std::shared_ptr<EventLoop> createEventLoop() {
    return std::make_shared<EventLoopWin32>();
}

}
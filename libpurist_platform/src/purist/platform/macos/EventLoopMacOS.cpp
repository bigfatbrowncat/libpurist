#include "EventLoopMacOS.h"

#include <purist/Platform.h>

#include <iostream>

namespace purist {

void EventLoopMacOS::run(const std::vector<std::shared_ptr<DeviceClassProvider>>& dcProviders) {

    while (!stopPending) {
        // No poll(): the macOS providers expose no event handles (the NSApp
        // run loop is pumped inside the display backend's processFd, which
        // paces the loop by blocking in the pump for the remainder of its
        // 16 ms frame budget). The iteration is EventLoopPoll's, minus the
        // polling half.

        // Processing every provider (the run-loop pump + the per-pump
        // synchronous repaint live in the windowed backend's processFd). The
        // shared iterator consumes exactly the handles getEventHandles()
        // returned — none on macOS.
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

void EventLoopMacOS::stop() {
    stopPending = true;
}

std::shared_ptr<EventLoop> createEventLoop() {
    return std::make_shared<EventLoopMacOS>();
}

}
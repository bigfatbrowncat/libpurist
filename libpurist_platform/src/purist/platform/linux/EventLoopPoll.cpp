#include "EventLoopPoll.h"

#include <purist/Platform.h>
#include <purist/exceptions.h>

#include <poll.h>

#include <cerrno>
#include <iostream>

namespace purist {

void EventLoopPoll::run(const std::vector<std::shared_ptr<DeviceClassProvider>>& dcProviders) {

    while (!stopPending) {
        // Building the list of fds
        std::vector<EventHandle> fds;
        for (auto& dcp : dcProviders) {
            auto fds_p = dcp->getEventHandles();
            fds.insert(fds.end(), fds_p.begin(), fds_p.end());
        }

        // The poll timeout: the default (100ms), capped by every provider's
        // getPollTimeout() — a provider whose timers have to fire promptly
        // (e.g. the GTK4 display backend's frame pump) reports its own
        // maximum wait; a negative value means "no constraint".
        int timeout = 100;
        for (auto& dcp : dcProviders) {
            int t = dcp->getPollTimeout();
            if (t >= 0 && t < timeout)
                timeout = t;
        }

        // Polling
        int ret = poll(fds.data(), fds.size(), timeout);
        if (ret < 0) {
            if (errno == EINTR)
                continue;
            throw errcode_exception(-errno, "Couldn't poll for events");
        }

        // Processing every fd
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

void EventLoopPoll::stop() {
    stopPending = true;
}

std::shared_ptr<EventLoop> createEventLoop() {
    return std::make_shared<EventLoopPoll>();
}

}
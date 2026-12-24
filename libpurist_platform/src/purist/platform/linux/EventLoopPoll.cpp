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

        // Polling
        int ret = poll(fds.data(), fds.size(), 100);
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
#pragma once

#include <purist/EventLoop.h>

namespace purist {

/*
 * The poll()-based event loop (Unix).
 *
 * Collects the event handles (pollfds) of all the DeviceClassProviders,
 * polls them with a 100 ms timeout and dispatches the ready ones back to
 * the providers.
 */
class EventLoopPoll : public EventLoop {
private:
    bool stopPending = false;

public:
    void run(const std::vector<std::shared_ptr<DeviceClassProvider>>& dcProviders) override;
    void stop() override;
};

}
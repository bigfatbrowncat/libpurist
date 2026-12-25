#pragma once

#include <purist/EventLoop.h>

namespace purist {

/*
 * The poll()-based event loop (Unix).
 *
 * Collects the event handles (pollfds) of all the DeviceClassProviders,
 * polls them (with the minimum of the providers' getPollTimeout()s and the
 * 100 ms default) and dispatches the ready ones back to the providers. The
 * loop also stops when a provider's shouldQuit() turns true.
 */
class EventLoopPoll : public EventLoop {
private:
    bool stopPending = false;

public:
    void run(const std::vector<std::shared_ptr<DeviceClassProvider>>& dcProviders) override;
    void stop() override;
};

}
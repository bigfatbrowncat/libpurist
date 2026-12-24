/*
 * The macOS event loop stub.
 *
 * macOS event loop isn't implemented yet. Note that macOS has poll()/kqueue,
 * so fd-based providers could partially work as they do on Unix, but windows
 * and keyboards aren't file descriptors there yet. The planned
 * implementation integrates the NSApplication run loop with the providers.
 */
#pragma once

#include <purist/EventLoop.h>

namespace purist {

class EventLoopMacOS : public EventLoop {
public:
    void run(const std::vector<std::shared_ptr<DeviceClassProvider>>& dcProviders) override;
    void stop() override;
};

}
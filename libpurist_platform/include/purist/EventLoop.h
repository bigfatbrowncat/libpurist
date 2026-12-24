#pragma once

#include <memory>
#include <vector>

namespace purist {

class DeviceClassProvider;

/*
 * The platform event loop.
 *
 * On Unix this is a poll()-based loop over the event handles of the
 * DeviceClassProviders. On Win32 it will pump the window message queue, and
 * on macOS it will run the application run loop (see the per-platform
 * implementations under src/purist/platform/{linux,win32,macos}/).
 */
class EventLoop {
public:
    virtual ~EventLoop() = default;

    // Runs the event loop until stop() is called.
    virtual void run(const std::vector<std::shared_ptr<DeviceClassProvider>>& dcProviders) = 0;
    virtual void stop() = 0;
};

// Creates the event loop of the current platform.
std::shared_ptr<EventLoop> createEventLoop();

}
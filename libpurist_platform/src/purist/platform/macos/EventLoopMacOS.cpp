#include "EventLoopMacOS.h"

#include <stdexcept>

namespace purist {

void EventLoopMacOS::run(const std::vector<std::shared_ptr<DeviceClassProvider>>& dcProviders) {
    // macOS event loop isn't implemented yet.
    // Planned: NSApplication run loop integration. macOS has poll()/kqueue,
    // so fd-based providers could partially work as they do on Unix, but
    // windows and keyboards aren't file descriptors there yet.
    throw std::logic_error("macOS event loop isn't implemented yet");
}

void EventLoopMacOS::stop() {
    // macOS event loop isn't implemented yet.
    throw std::logic_error("macOS event loop isn't implemented yet");
}

std::shared_ptr<EventLoop> createEventLoop() {
    return std::make_shared<EventLoopMacOS>();
}

}
#include "EventLoopWin32.h"

#include <stdexcept>

namespace purist {

void EventLoopWin32::run(const std::vector<std::shared_ptr<DeviceClassProvider>>& dcProviders) {
    // Win32 event loop isn't implemented yet.
    // Planned: a GetMessage/TranslateMessage/DispatchMessage message pump
    // that dispatches window/message-queue events to the providers.
    throw std::logic_error("Win32 event loop isn't implemented yet");
}

void EventLoopWin32::stop() {
    // Win32 event loop isn't implemented yet.
    throw std::logic_error("Win32 event loop isn't implemented yet");
}

std::shared_ptr<EventLoop> createEventLoop() {
    return std::make_shared<EventLoopWin32>();
}

}
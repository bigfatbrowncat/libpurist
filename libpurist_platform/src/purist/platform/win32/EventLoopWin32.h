/*
 * The Win32 event loop stub.
 *
 * Win32 event loop isn't implemented yet. The planned implementation is a
 * message pump (GetMessage/TranslateMessage/DispatchMessage) where the
 * providers wait on native Win32 handles (see purist::EventHandle).
 */
#pragma once

#include <purist/EventLoop.h>

namespace purist {

class EventLoopWin32 : public EventLoop {
public:
    void run(const std::vector<std::shared_ptr<DeviceClassProvider>>& dcProviders) override;
    void stop() override;
};

}
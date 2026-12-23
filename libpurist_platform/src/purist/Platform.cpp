#include <purist/Platform.h>
#include <purist/EventLoop.h>
#include "global_init.h"

#include <memory>

namespace purist {

Platform::Platform()
        : eventLoop(createEventLoop()) { 
    //fix_ld_library_path();
}

void Platform::run(const std::vector<std::shared_ptr<DeviceClassProvider>>& dcProviders) {
    eventLoop->run(dcProviders);
}

void Platform::stop() {
    eventLoop->stop();
}

Platform::~Platform() {
    
}

}
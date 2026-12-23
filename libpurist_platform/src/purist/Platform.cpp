#include <purist/Platform.h>
#include <purist/EventLoop.h>
#include "global_init.h"

#include <memory>

namespace purist {

Platform::Platform()
        : eventLoop(createEventLoop()),
          // The display platform and the graphics backend are chosen at
          // build time (see the build-time selection in
          // libpurist_platform/CMakeLists.txt).
          graphicsBackend(graphics::GraphicsBackend::PURIST_GRAPHICS_BACKEND),
          displayPlatform(graphics::DisplayPlatform::PURIST_DISPLAY_PLATFORM) { 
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
#pragma once

//#include <purist/graphics/DisplayContentsHandler.h>
//#include <purist/input/KeyboardHandler.h>

#include <purist/EventHandle.h>
#include <purist/EventLoop.h>
#include <purist/graphics/Backend.h>
#include <purist/graphics/DisplayPlatform.h>

#include <memory>
#include <vector>

namespace purist {

// Provides all the devices of a specific class, 
// that should be treated the same way,
// like all keyboards or all GPUs.
class DeviceClassProvider {
public:
    // Returns the event handles for all the open devices
    virtual std::vector<EventHandle> getEventHandles() = 0;
    // This function should be called after the poll is done
    virtual void updateHardware() = 0;
    // This function takes iterator to the begin of the event handles
    // of a provider and has to be iterated to the end of them
    // by the implementation
    virtual void processFd(std::vector<EventHandle>::iterator& iter) = 0;
    // The maximum time (in milliseconds) the event loop may wait in poll()
    // before this provider needs to run again — a provider whose timers have
    // to fire promptly (e.g. the GTK4 display backend's 16ms frame pump)
    // reports its own maximum wait. A negative value (the default) means "no
    // constraint": the event loop's own default timeout applies. The event
    // loop polls with the minimum of all the providers' timeouts and the
    // default.
    virtual int getPollTimeout() { return -1; }
    // True when the provider asks the event loop to stop — e.g. the user
    // closed the display backend's window. The event loop checks it after
    // every iteration and stops as if stop() had been called. The default
    // never requests quitting.
    virtual bool shouldQuit() { return false; }
};

/*
 * The platform object: it owns the event loop and contains the display
 * platform and the graphics backend purist runs on.
 *
 * Both values are chosen at build time (see the build-time selection in
 * libpurist_platform/CMakeLists.txt) and kept inside the object for the
 * whole run; they are read back through getDisplayPlatform()/
 * getGraphicsBackend() (e.g. to create the visual provider with
 * createVisualProvider).
 */
class Platform {
private:
    // Forbidding object copying
    Platform(const Platform& other) = delete;
    Platform& operator = (const Platform& other) = delete;

    std::shared_ptr<EventLoop> eventLoop;

    const graphics::GraphicsBackend graphicsBackend;
    const graphics::DisplayPlatform displayPlatform;
public:
    Platform();
    virtual ~Platform();

    // The build-time chosen graphics backend and display platform.
    graphics::GraphicsBackend getGraphicsBackend() const { return graphicsBackend; }
    graphics::DisplayPlatform getDisplayPlatform() const { return displayPlatform; }

    void run(const std::vector<std::shared_ptr<DeviceClassProvider>>& dcProviders);

    // void run(
    //     std::shared_ptr<graphics::DisplayContentsHandler> contents, 
    //     std::shared_ptr<input::KeyboardHandler> keyboardHandler);
    
    void stop();
};

}
/*
 * The macOS Metal display backend stub (the WindowCocoa display platform).
 *
 * The WindowCocoa display backend isn't implemented yet. The planned
 * implementation is windowed: one NSWindow per NSScreen, a CAMetalLayer per
 * window and NSWindowDidBecomeKey/NSApplicationDidChangeScreenParameters
 * notifications for the hotplug tracking.
 */
#pragma once

#include <purist/graphics/DisplayBackend.h>

namespace purist::graphics {

class MetalDisplayBackend : public DisplayBackend {
public:
    MetalDisplayBackend();
    virtual ~MetalDisplayBackend();

    DisplayPlatform getPlatform() const override;
    GraphicsBackend getBackend() const override;
    std::vector<std::shared_ptr<Display>> getDisplays() const override;

    std::vector<EventHandle> getEventHandles() override;
    void processFd(std::vector<EventHandle>::iterator& iter) override;
    void updateHardware() override;
};

}
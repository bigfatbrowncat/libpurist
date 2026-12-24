/*
 * The WindowGTK4 display backend stub.
 *
 * WindowGTK4 isn't implemented yet. The planned implementation shows the
 * contents in a window inside Wayland or XOrg via GTK4: one GtkWindow per
 * screen, rendering with GLES2 (or Raster) into a surface of the window,
 * and the window resize notifications driving the mode changes (the
 * contents handler is asked with supportsCustom == true, so it may propose
 * a custom size and the window gets resized to it).
 */
#pragma once

#include <purist/graphics/DisplayBackend.h>

namespace purist::graphics {

class GTK4DisplayBackend : public DisplayBackend {
public:
    GTK4DisplayBackend();
    virtual ~GTK4DisplayBackend();

    DisplayPlatform getPlatform() const override;
    GraphicsBackend getBackend() const override;
    std::vector<std::shared_ptr<Display>> getDisplays() const override;

    std::vector<EventHandle> getEventHandles() override;
    void processFd(std::vector<EventHandle>::iterator& iter) override;
    void updateHardware() override;
};

}
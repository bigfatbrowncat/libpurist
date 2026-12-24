/*
 * The Win32 DX11 display backend stub (the WindowWin32 display platform).
 *
 * The WindowWin32 display backend isn't implemented yet. The planned
 * implementation is windowed: one window (HWND) per monitor, a DXGI swap
 * chain per window and WM_DISPLAYCHANGE for the hotplug tracking.
 */
#pragma once

#include <purist/graphics/DisplayBackend.h>

namespace purist::graphics {

class DX11DisplayBackend : public DisplayBackend {
public:
    DX11DisplayBackend();
    virtual ~DX11DisplayBackend();

    DisplayPlatform getPlatform() const override;
    GraphicsBackend getBackend() const override;
    std::vector<std::shared_ptr<Display>> getDisplays() const override;

    std::vector<EventHandle> getEventHandles() override;
    void processFd(std::vector<EventHandle>::iterator& iter) override;
    void updateHardware() override;
};

}
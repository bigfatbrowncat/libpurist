#pragma once

#include <purist/Platform.h>
#include <purist/graphics/Backend.h>
#include <purist/graphics/DisplayPlatform.h>
#include <purist/graphics/Display.h>

#include <memory>
#include <vector>

namespace purist::graphics {

/*
 * The platform-specific display backend: it enumerates the displays and
 * their modes, tracks hotplug and presents the rendered contents.
 *
 * On Linux the BareKMSDRM implementation is a DRM/KMS card doing kernel
 * modesetting and page flips. On Win32 and macOS the Window* implementations
 * will be windowed (a DXGI swap chain on an HWND, a CAMetalLayer in an
 * NSView), and WindowGTK4 will be a GTK4 window inside Wayland or XOrg;
 * those aren't implemented yet.
 *
 * A windowed (Window*) display isn't fixed to a single mode: its window can
 * be resized by the user or by the application itself. When the contents
 * handler is asked to choose the mode (see DisplayContentsHandler::
 * chooseMode), a windowed backend offers the single mode matching the
 * current window size with supportsCustom == true; if the handler returns a
 * custom mode instead, the backend resizes the window to it.
 */
class DisplayBackend : public DeviceClassProvider {
public:
    virtual ~DisplayBackend() = default;

    // The display platform this backend runs on (BareKMSDRM, WindowGTK4,
    // WindowCocoa or WindowWin32).
    virtual DisplayPlatform getPlatform() const = 0;

    // The graphics backend used for rendering and presentation.
    virtual GraphicsBackend getBackend() const = 0;

    // All the currently connected displays.
    virtual std::vector<std::shared_ptr<Display>> getDisplays() const = 0;

    /*
     * True when the displays of this backend can use a custom mode: the
     * Window* platforms (their windows can be resized, so the contents
     * handler may propose its own size) and false for BareKMSDRM (the
     * contents handler must choose one of the display's modes).
     */
    bool supportsCustomModes() const { return getPlatform() != DisplayPlatform::BareKMSDRM; }
};

}
#pragma once

#include <memory>
#include <list>
#include <cstdint>
#include <string>

#include <stdexcept>

namespace purist::graphics {

class Mode;
class TargetSurface;
class Display;

/*
    A frame the contents handler rendered offscreen, ready for the display
    backend to present: a dma-buf file descriptor, its DRM layout modifier
    (0 = linear; NVIDIA exports its optimally-tiled buffers with a private
    block-linear modifier) and the row pitch of plane 0 in bytes.

    An empty frame (dmaBufFd < 0) means "nothing to present" — the display
    backend shows whatever drawIntoBuffer rendered into the target itself
    (the BareKMSDRM framebuffer, a mapped Raster buffer).
*/
struct PresentedFrame {
    int dmaBufFd = -1;       // the dma-buf fd; the taker owns and closes it
    uint64_t modifier = 0;   // the DRM layout modifier of the buffer
    uint32_t stride = 0;     // the row pitch of plane 0, in bytes
};

/*
    Implemented on the user side.
    The user implementation 
*/
class DisplayContentsHandler {
public:
    virtual ~DisplayContentsHandler() = default;

    /*
        The window title the app wants. The Window* platforms set it as the
        window's title (the titlebar and the compositor's window list show
        it); BareKMSDRM has no window and ignores it. The default is the
        empty string — the window stays untitled.

        Queried once, when the backend creates the window.
    */
    virtual std::string title() { return ""; }

    /*
        The user implementation should return the graphics mode to use.

        supportsCustom == false (the BareKMSDRM platform): the modes list
        contains all the modes supported by the display and the returned
        mode must be one of them. The standard implementation returns the
        first mode in the list (the highest resolution / refreshing rate).

        supportsCustom == true (the Window* platforms): unlike a framebuffer
        that occupies the entire display all the time, a window can be
        resized by the user or by the application itself, so the modes list
        contains exactly one mode — the current window size. The user
        implementation either returns that very mode (accepting the current
        size and being prepared to use it) or creates a new Mode with the
        desired width and height; in the latter case the window is resized
        by the application.

        Throws std::logic_error when the modes list is empty.
    */
    virtual std::shared_ptr<Mode> chooseMode(const std::list<std::shared_ptr<Mode>>& modes, bool supportsCustom) {
        if (modes.empty()) {
            throw std::logic_error("chooseMode: the modes list is empty");
        }
        return modes.front();
    }

    /*
        The user implementation should draw the contents of the screen into the specified target
    */
    virtual void drawIntoBuffer(std::shared_ptr<Display> display, std::shared_ptr<TargetSurface> target) = 0;

    /*
        Called by the display backend after drawIntoBuffer. A contents
        handler that renders offscreen (the Vulkan overlay of WindowGTK4
        exports its scene image as a dma-buf every frame) hands the rendered
        frame to the backend here; the default implementation returns an
        empty frame (dmaBufFd < 0). The taker owns dmaBufFd: it must close
        it after the import (or defensively when the frame is replaced
        before it is consumed).
    */
    virtual PresentedFrame takePresentedFrame() {
        return PresentedFrame();
    }
};

}
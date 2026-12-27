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
        Called by the WindowWin32 backend once it has created (and, on a
        resize, re-created) its D3D11 device and the full-window scene
        texture, and before the first drawIntoBuffer: a contents handler that
        renders through a native graphics stack over those can adopt them here
        (the ANGLE-over-D3D11 Skia overlay builds its EGL stack over the device
        and wraps the scene texture in an EGL pbuffer).

        device is the backend's ID3D11Device, sceneTexture its ID3D11Texture2D
        (the scene render target / the blit's source); width/height are the
        scene texture's size in device pixels. Called again (re-point) whenever
        the scene texture is re-created, so the handler must release whatever it
        took from the previous call before adopting the new one.

        The default is a no-op: the Raster / GLES2 / Vulkan overlays do not
        need a native context (they render into the target themselves or
        offscreen). The Metal overlay (macOS) DOES adopt one: the
        WindowCocoa backend hands it the id<MTLDevice> + the NSView (the
        overlay derives its CAMetalLayer / NSWindow from there in its own
        game-thread init).
    */
    virtual void setNativeGraphicsContext(void* device, void* sceneTexture,
                                          uint32_t width, uint32_t height) {
        (void)device; (void)sceneTexture; (void)width; (void)height;
    }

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

    /*
        The display backend's frame-sync notification, called SYNCHRONOUSLY
        when the window's pixel size changes (the WindowCocoa backend's
        windowDidResize) and at the end of every event-loop pump (the
        pump-driven repaints of the full-screen-transition animations track
        the animating size). The threaded-mode frontend uses it to drive its
        synchronous-resize repaint (the new-size frame is presented from the
        resize CATransaction — see docs/design/macos-metal-cocoa-resize.md);
        a handler that early-returns when the size is unchanged makes the
        per-pump call cheap. The default is a no-op (the callback-mode
        platforms pull the size themselves).
    */
    virtual void onFrameSync(uint32_t w, uint32_t h) {
        (void)w; (void)h;
    }
};

}
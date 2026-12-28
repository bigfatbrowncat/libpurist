/*
 * The WindowCocoa display backend (macOS): an NSWindow with a CAMetalLayer
 * content view, presented directly by the Metal Skia overlay.
 *
 * This is a port of libgamewindow's cocoa window layer
 * (platform/cocoa/window.mm) onto libpurist's graphics stack. Every piece of
 * the window/transition design is preserved verbatim: the custom full-screen
 * transition (the green button), the two transition watchdogs, the
 * constrainFrameRect bypass, the synchronous-resize handshake (windowDidResize
 * -> the contents handler's onFrameSync, presented from the resize
 * CATransaction), the ResizeAspect contents gravity, the held-key dedup /
 * focus-loss flush and the TETRIS_FS_TEST hook. Only
 * the *renderer* is swapped: libgamewindow's cocoa renderer hooks become
 * libpurist's SkiaMetalOverlay (the game runs on a dedicated game thread —
 * threaded mode — this backend only pumps events and drives the synchronous
 * resize handshake from the main thread).
 */
#pragma once

#include <purist/graphics/DisplayBackend.h>
#include <purist/graphics/Display.h>
#include <purist/graphics/Mode.h>

#include <memory>
#include <vector>

namespace purist::graphics {

class DisplayContentsHandler;

}  // namespace purist::graphics

namespace purist::input {

class KeyboardHandler;

}  // namespace purist::input

namespace purist::graphics {

// The single mode a WindowCocoa display offers: the window's initial size at
// 60 Hz. A windowed backend isn't fixed to a hardware mode — the window can
// be resized by the user or the application (the synchronous-resize
// handshake), so the contents handler may propose a custom size. The mode's
// width/height are the window size in POINTS (the TETRIS_WINDOW_SIZE
// semantics; the CAMetalLayer scales the drawable by the window's
// backingScaleFactor).
class CocoaMode : public Mode {
public:
    CocoaMode(uint32_t width, uint32_t height) : width(width), height(height) {}
    uint32_t getWidth() const override { return width; }
    uint32_t getHeight() const override { return height; }
    float getFreq() const override { return 60.0f; }
private:
    uint32_t width;
    uint32_t height;
};

// The window's display: one CAMetalLayer, presented directly by the Metal
// Skia overlay (the game thread owns the renderer and every Metal submit;
// this backend only pumps events + the resize handshake).
class CocoaDisplay : public Display {
public:
    CocoaDisplay() = default;
    const Mode& getMode() const override;
    // The backend's window identifier (there is exactly one window).
    uint32_t getNativeId() const override { return 0; }
    uint32_t getFramebuffersCount() const override { return 1; }
    GraphicsBackend getBackend() const override { return GraphicsBackend::Metal; }
    DisplayPlatform getPlatform() const override { return DisplayPlatform::WindowCocoa; }
    // The backend sets the display's current mode (the negotiated window size).
    void setMode(std::shared_ptr<Mode> mode);
private:
    std::shared_ptr<Mode> mode;
};

/*
 * The WindowCocoa display backend. Only the Metal graphics backend is
 * supported (the scene is rendered by the Metal Skia overlay, which presents
 * the per-frame drawable of this backend's CAMetalLayer directly).
 *
 * Threading: the game runs on a DEDICATED GAME THREAD (libpurist's threaded
 * mode — the frontend's run(overlay)); this backend lives on the main thread
 * and only (a) pumps the NSApp events (processFd), (b) drives the
 * synchronous-resize handshake (windowDidResize -> contents->onFrameSync,
 * presented from the resize CATransaction) and (c) runs the full-screen
 * transition watchdogs. The CAMetalLayer is created and installed HERE, on
 * the main thread, before the window is shown (the diag/metaltest3 bisection:
 * an off-main / dispatch_async-installed layer is never composited).
 */
class WindowCocoa : public DisplayBackend {
public:
    // contents: the display contents handler (title / setNativeGraphicsContext /
    // chooseMode / onFrameSync). keyboardHandler (optional, default nullptr):
    // the input handler the backend forwards the window's key events to (its
    // layoutCodes AND rawCodes are the kVK_* hardware key codes).
    // Throws std::runtime_error when the window or the Metal layer cannot be
    // set up (after tearing the partial setup down).
    WindowCocoa(std::shared_ptr<DisplayContentsHandler> contents,
                std::shared_ptr<purist::input::KeyboardHandler> keyboardHandler = nullptr);
    ~WindowCocoa() override;

    // Forbidding object copying
    WindowCocoa(const WindowCocoa&) = delete;
    WindowCocoa& operator=(const WindowCocoa&) = delete;

    DisplayPlatform getPlatform() const override;
    GraphicsBackend getBackend() const override;
    std::vector<std::shared_ptr<Display>> getDisplays() const override;

    // Cocoa event handles aren't file descriptors: the providers expose none
    // (the NSApp events are pumped inside processFd, which paces the loop by
    // blocking in nextEventMatchingMask: until the frame budget elapses).
    std::vector<EventHandle> getEventHandles() override;
    // The frame pump: the transition watchdogs, the animating-size tracker +
    // the per-pump synchronous repaint (the libgamewindow main loop's
    // repaintSynchronous role), the TETRIS_FS_TEST hook
    // and the NSApp event pump.
    void processFd(std::vector<EventHandle>::iterator& iter) override;
    // No-op: the window size is read live (windowDidResize) each pump, so
    // there is no hardware configuration to refresh.
    void updateHardware() override;
    // The frame budget cap (16 ms), so the event pump blocks at most that long.
    int getPollTimeout() override;
    // True once the user closed the window: the event loop stops as if stop()
    // had been called.
    bool shouldQuit() override;

    // The implementation (defined in the .mm). Public because the .mm's ObjC
    // view / window / delegate classes reach the Impl through the file-scope
    // s_self pointer (single window, single thread), mirroring libgamewindow's
    // global window state.
    struct Impl;

private:
    std::unique_ptr<Impl> impl;
};

}  // namespace purist::graphics
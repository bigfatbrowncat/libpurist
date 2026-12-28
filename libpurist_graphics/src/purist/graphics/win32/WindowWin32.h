/*
 * The WindowWin32 display backend (Windows): a never-flickering, freely
 * resizable Direct3D 11 window via DirectComposition.
 *
 * This is a port of libgamewindow's win32 window layer
 * (platform/win32/window.cpp) — the "noflicker_directx_window" proof of
 * concept — onto libpurist's graphics stack. Every piece of the presentation
 * design is preserved verbatim: the window class, the swap-chain
 * configuration (FLIP_SEQUENTIAL, 2 back buffers, B8G8R8A8, AlphaMode IGNORE),
 * the per-resize present sequence (the POC's two-present pair), the Intel
 * adapter vblank wait and the full-screen-blit pipeline. Only the *renderer*
 * is swapped: libgamewindow's bgfx/ANGLE renderer hooks become libpurist's
 * graphics stack — the Skia overlay on ANGLE-over-D3D11 renders the scene into
 * the scene texture (an EGL pbuffer over it, adopted through
 * DisplayContentsHandler::setNativeGraphicsContext), and this backend blits
 * that texture to the composition swap chain's back buffer and presents it on
 * the same D3D11 immediate context. The frame handover stays a no-op
 * (takePresentedFrame returns an empty frame), exactly as in libgamewindow.
 *
 * Threading: a single window on a single (UI) thread; the game runs on that
 * thread, driven from this backend's frame pump (processFd), mirroring
 * libgamewindow's callback model and the GTK4 backend's onRender flow — not
 * the per-monitor plan the old DX11 stub described.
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

// The single mode a WindowWin32 display offers: the window's current size at
// 60 Hz. A windowed backend isn't fixed to a hardware mode — the window can
// be resized by the user or the application, so the contents handler may
// propose a custom size (see DisplayContentsHandler::chooseMode). The mode's
// width/height are the OUTER window size in device pixels (libgamewindow's
// TETRIS_WINDOW_SIZE semantics); the scene texture and the swap chain are
// sized to the window's real client area (GetClientRect).
class Win32Mode : public Mode {
public:
    Win32Mode(uint32_t width, uint32_t height) : width(width), height(height) {}
    uint32_t getWidth() const override { return width; }
    uint32_t getHeight() const override { return height; }
    float getFreq() const override { return 60.0f; }
private:
    uint32_t width;
    uint32_t height;
};

// The window's display: one framebuffer, presented with the D3D11 backend
// (the scene is rendered offscreen by the ANGLE Skia overlay into the scene
// texture and blitted to the composition swap chain).
class Win32Display : public Display {
public:
    Win32Display() = default;
    const Mode& getMode() const override;
    // The backend's window identifier (there is exactly one window).
    uint32_t getNativeId() const override { return 0; }
    uint32_t getFramebuffersCount() const override { return 1; }
    GraphicsBackend getBackend() const override { return GraphicsBackend::D3D11; }
    DisplayPlatform getPlatform() const override { return DisplayPlatform::WindowWin32; }
    // The backend sets the display's current mode (the negotiated window size).
    void setMode(std::shared_ptr<Mode> mode);
private:
    std::shared_ptr<Mode> mode;
};

/*
 * The WindowWin32 display backend. Only the D3D11 graphics backend is
 * supported (the scene is rendered offscreen by the ANGLE-over-D3D11 Skia
 * overlay into the scene texture and presented through DirectComposition).
 */
class WindowWin32 : public DisplayBackend {
public:
    // contents: the display contents handler (title / setNativeGraphicsContext /
    // chooseMode / drawIntoBuffer / takePresentedFrame). keyboardHandler
    // (optional, default nullptr): the input handler the backend forwards the
    // window's key events to (its layoutCodes are virtual-key codes, its
    // rawCodes the hardware scan codes).
    // Throws std::runtime_error when the D3D11 device, the window or the
    // DirectComposition binding cannot be set up (after tearing the partial
    // setup down).
    WindowWin32(std::shared_ptr<DisplayContentsHandler> contents,
                std::shared_ptr<purist::input::KeyboardHandler> keyboardHandler = nullptr);
    ~WindowWin32() override;

    // Forbidding object copying
    WindowWin32(const WindowWin32&) = delete;
    WindowWin32& operator=(const WindowWin32&) = delete;

    DisplayPlatform getPlatform() const override;
    GraphicsBackend getBackend() const override;
    std::vector<std::shared_ptr<Display>> getDisplays() const override;

    // Win32 event handles aren't file descriptors: the providers expose none
    // (the window's messages are pumped inside processFd, which paces the loop
    // by sleeping the remainder of its frame budget).
    std::vector<EventHandle> getEventHandles() override;
    // The frame pump: drain the message queue (a resize — WM_NCCALCSIZE —
    // renders + blits + presents the new-size frame inline), then drive + blit
    // + present one frame unless the pump already did, then sleep the rest of
    // the 16 ms budget.
    void processFd(std::vector<EventHandle>::iterator& iter) override;
    // No-op: the window size is read live (WM_NCCALCSIZE) each frame, so there
    // is no hardware configuration to refresh.
    void updateHardware() override;
    // The frame budget cap (16 ms), so the event loop wakes up in time.
    int getPollTimeout() override;
    // True once the user closed the window (or pressed the quit key): the event
    // loop stops as if stop() had been called.
    bool shouldQuit() override;

    // The implementation (defined in the .cpp). Public because the window proc
    // — a file-scope function in the .cpp — reaches the Impl through a
    // file-scope "this" pointer (single window, single thread), mirroring
    // libgamewindow's global window state.
    struct Impl;

private:
    std::unique_ptr<Impl> impl;
};

}  // namespace purist::graphics
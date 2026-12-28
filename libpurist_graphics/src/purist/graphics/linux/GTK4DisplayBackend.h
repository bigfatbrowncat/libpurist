/*
 * The WindowGTK4 display backend (Linux): shows the contents in a resizable
 * window inside Wayland or XOrg via GTK4. The scene is rendered offscreen by
 * the Vulkan graphics backend (the Vulkan Skia overlay's scene image) and
 * exported as a dma-buf every frame; this backend imports it into the
 * window's GtkGLArea *natural* GLES2 context (created by GDK) and blits it
 * 1:1 as a full-frame triangle — GPU to GPU, no CPU copy anywhere. Only the
 * texture crosses the Vulkan/GL boundary (the buffer is shared through the
 * kernel's dma-buf/prime).
 *
 * Ported from libgamewindow's platform/gtk/window.cpp — the glsync design:
 *   - A resizable window whose content is a GtkGLArea, presented by the
 *     compositor's frame clock (GDK's X11 backend implements
 *     _NET_WM_SYNC_REQUEST internally; the Wayland backend paces on the frame
 *     clock — the GL area's "render" signal fires once per displayed frame).
 *   - An AdwHeaderBar titlebar makes the window CSD by construction on both
 *     window managers (the compositor draws no server-side decoration).
 *   - The GSK renderer is chosen from the display type (cairo on X11, vulkan
 *     on Wayland) before GSK picks one — the GL-based GSK renderers flicker
 *     under X11/Mutter on resize.
 *   - The area's natural context is GLES2 (on some GPUs — e.g. NVIDIA — an
 *     on-screen 3D context that is not GLESv2 flickers); everything this
 *     backend draws is GLES2-core.
 *
 * Single-threaded: GTK/GDK must run on the app's main thread, and the game
 * runs inside the GL area's "render" callback (paced by the compositor's
 * frame clock). The backend is created on the main thread (createVisualProvider)
 * and its getEventHandles()/processFd() integrate the GLib main context into
 * the platform's poll()-based event loop; the window's close button stops the
 * loop through shouldQuit().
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

// The single mode a WindowGTK4 display offers: the window's current size at
// 60 Hz. A windowed backend isn't fixed to a hardware mode — the window can
// be resized by the user or the application, so the contents handler may
// propose a custom size (see DisplayContentsHandler::chooseMode).
class GTK4Mode : public Mode {
public:
    GTK4Mode(uint32_t width, uint32_t height) : width(width), height(height) {}
    uint32_t getWidth() const override { return width; }
    uint32_t getHeight() const override { return height; }
    float getFreq() const override { return 60.0f; }
private:
    uint32_t width;
    uint32_t height;
};

// The window's display: one framebuffer, presented with the Vulkan backend
// (the scene is rendered offscreen and blitted into the window's GL area).
class GTK4Display : public Display {
public:
    GTK4Display() = default;
    const Mode& getMode() const override;
    // The backend's window identifier (there is exactly one window).
    uint32_t getNativeId() const override { return 0; }
    uint32_t getFramebuffersCount() const override { return 1; }
    GraphicsBackend getBackend() const override { return GraphicsBackend::Vulkan; }
    DisplayPlatform getPlatform() const override { return DisplayPlatform::WindowGTK4; }
    // The backend sets the display's current mode (the negotiated window size).
    void setMode(std::shared_ptr<Mode> mode);
private:
    std::shared_ptr<Mode> mode;
};

/*
 * The WindowGTK4 display backend. Only the Vulkan graphics backend is
 * supported (the scene is rendered offscreen by the Vulkan Skia overlay and
 * presented as a dma-buf in the window's GL area); Raster on GTK4 is deferred.
 */
class GTK4DisplayBackend : public DisplayBackend {
public:
    // contents: the display contents handler (title / chooseMode /
    // drawIntoBuffer / takePresentedFrame). keyboardHandler (optional, default
    // nullptr): the input handler the backend forwards the window's GDK key
    // events to (its keyvals are xkb keysyms, its rawCodes the GDK hardware
    // keycodes).
    // Throws std::runtime_error when the window, the GL context or the
    // dma-buf import cannot be set up (after tearing the partial setup down).
    GTK4DisplayBackend(std::shared_ptr<DisplayContentsHandler> contents,
                       std::shared_ptr<purist::input::KeyboardHandler> keyboardHandler = nullptr);
    ~GTK4DisplayBackend() override;

    // Forbidding object copying
    GTK4DisplayBackend(const GTK4DisplayBackend&) = delete;
    GTK4DisplayBackend& operator=(const GTK4DisplayBackend&) = delete;

    DisplayPlatform getPlatform() const override;
    GraphicsBackend getBackend() const override;
    std::vector<std::shared_ptr<Display>> getDisplays() const override;

    // GLib main context integration: the pollfds g_main_context_query()
    // reports, dispatched back through g_main_context_check()/dispatch() in
    // processFd() (the event loop polls them in between).
    std::vector<EventHandle> getEventHandles() override;
    void processFd(std::vector<EventHandle>::iterator& iter) override;
    // No-op: the window size is read live from the GL area each frame, so
    // there is no hardware configuration to refresh.
    void updateHardware() override;
    // The GLib main context's next timer deadline (the frame pump), so the
    // event loop's poll() wakes up in time; -1 when GLib has no timeout.
    int getPollTimeout() override;
    // True once the user closed the window (the close button): the event loop
    // stops as if stop() had been called.
    bool shouldQuit() override;

    // The implementation (defined in the .cpp). Public because the GTK/GDK
    // signal callbacks — file-scope functions in the .cpp — receive an Impl*
    // as their user data and cast it back.
    struct Impl;

private:
    std::unique_ptr<Impl> impl;
};

}  // namespace purist::graphics
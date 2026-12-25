// The WindowGTK4 display backend (Linux): shows the contents in a resizable
// window inside Wayland or XOrg via GTK4, presented with the Vulkan graphics
// backend.
//
// X11 and Wayland, one code path — the glsync-x11-cairo-decorations design
// (ported from libgamewindow's platform/gtk/window.cpp):
//
//   - GDK's X11 backend implements _NET_WM_SYNC_REQUEST internally and the
//     Wayland backend paces on the frame clock: the GL area's "render" signal
//     fires once per displayed frame. No XSync code here.
//   - An AdwHeaderBar titlebar makes the window CSD by construction on both
//     window managers: the compositor draws no server-side decoration.
//   - GSK's GL-based renderers composite the GL area's texture on their own
//     resize schedule and flicker under X11/Mutter; the "cairo" renderer
//     composites synchronously every frame, and "vulkan" is used on Wayland.
//     The choice is made before GSK picks a renderer (see init()).
//
// Frame transfer (renderer -> window), GPU to GPU, no CPU copy:
//   The scene is rendered offscreen by the Vulkan Skia overlay into an image
//   that is exactly the window's device-pixel size (re-created on resize).
//   Each frame that image is exported as a dma-buf (the overlay's present path
//   waits for the GPU, so the fd always refers to a completed frame) and handed
//   to this backend through DisplayContentsHandler::takePresentedFrame(). This
//   layer imports the dma-buf into the GL area's *natural* GLES2 context (C1,
//   created by GDK) with eglCreateImage(EGL_LINUX_DMA_BUF_EXT,
//   DRM_FORMAT_ABGR8888, ...) + glEGLImageTargetTexture2DOES on a persistent
//   texture name, and blits it 1:1 full-frame. Only the texture crosses the
//   Vulkan/GL boundary — the buffer is shared through the kernel's dma-buf/
//   prime; there is no second GL context and no other GPU state shared between
//   the two APIs.
//
//   C1 is GLES2 (gtk_gl_area_set_allowed_apis(GLES) + required version 2.0):
//   on some GPUs (NVIDIA) any on-screen 3D context for GTK4 that is not GLESv2
//   flickers. Everything this layer draws is GLES2-core.
//
// Per-frame ordering inside the render callback (single-threaded: GTK/GDK must
// run on the app's main thread and the game runs inside this callback, paced by
// the compositor's frame clock):
//   1. glFinish() on C1 — the previous frame's blit read the scene texture (the
//      imported EGLImage); flush it so the image can be re-targeted and
//      destroyed without a GPU use-after-free.
//   2. contents->drawIntoBuffer() — the frontend updates the game and renders
//      the scene (Skia, Vulkan, offscreen) and flushes+submits it.
//   3. contents->takePresentedFrame() — the overlay exports the scene image as
//      a dma-buf; import it into the scene texture and re-target. The previous
//      frame's image is destroyed only once the new one is bound — on import
//      failure the previous frame is kept and the blit re-copies it (no
//      flicker). The client keeps ownership of the dma-buf fd across
//      eglCreateImage (the image pins the GEM object by handle, not the fd),
//      so the fd is closed on both outcomes.
//   4. Clear the area's texture with the scene's background (0x101018 — covers
//      a freshly exposed resize strip, whose pixels the blit does not touch) and
//      draw a full-frame triangle sampling the scene texture 1:1 (pinned
//      top-left; the texture is always exactly the window's size, so nothing is
//      stretched).
//
// Orientation: the scene texture's row 0 (v=0) is the *top* of the scene
// (Vulkan NDC +Y), and the window top is NDC y=+1 — the blit triangle's uv is
// therefore v-flipped relative to the classic desktop-GL oversized triangle.
//
// Epoxy before EGL: epoxy defines __khrplatform_h_ itself, which suppresses the
// duplicate khronos enum in the real KHR/khrplatform.h pulled in by EGL. epoxy
// also maps every gl* entry point to an epoxy_-prefixed symbol (gl_generated.h),
// so this backend's GL calls never collide with the libGLESv2 the BareKMSDRM
// EGL render context links against.
#include "GTK4DisplayBackend.h"

#include <epoxy/gl.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <libdrm/drm_fourcc.h>
#include <gtk/gtk.h>
#include <adwaita.h>
#include <gdk/gdk.h>

#include <purist/graphics/DisplayContentsHandler.h>
#include <purist/graphics/TargetSurface.h>
#include <purist/input/KeyboardHandler.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <list>
#include <memory>
#include <stdexcept>
#include <string>
#include <unordered_set>
#include <unistd.h>
#include <vector>

namespace purist::graphics {

// ---------------------------------------------------------------------------
// the window's target surface (the Vulkan path): reports the window's current
// device-pixel size — the overlay re-creates its scene image when the size
// changes. GPU-rendered: no CPU-mapped buffer and no native handle.
// ---------------------------------------------------------------------------
namespace {

class GTK4TargetSurface : public TargetSurface {
public:
    explicit GTK4TargetSurface(GtkWidget* area) : area(area) {}

    // gtk_widget_get_width/height return -1 before the first allocation.
    uint32_t getWidth() const override {
        int w = gtk_widget_get_width(area);
        return w > 0 ? (uint32_t)w * (uint32_t)gtk_widget_get_scale_factor(area) : 0;
    }
    uint32_t getHeight() const override {
        int h = gtk_widget_get_height(area);
        return h > 0 ? (uint32_t)h * (uint32_t)gtk_widget_get_scale_factor(area) : 0;
    }
    // The Vulkan overlay ignores the stride (it renders into its own scene
    // image); report the RGBA8 row pitch for completeness.
    uint32_t getStride() const override { return getWidth() * 4; }
    uint32_t getNativeHandle() const override { return 0; }
    NativeHandleType getNativeHandleType() const override { return NativeHandleType::None; }
    uint8_t* getMappedBuffer() const override { return nullptr; }

private:
    GtkWidget* area;
};

// The full-frame blit (C1, GLES2): one oversized triangle covering the
// viewport, sampling the scene texture 1:1. The scene texture is always
// exactly the window's device size (re-created by the overlay on resize,
// re-imported every frame), so the triangle is a pure 1:1 copy — no scaling,
// no stretching of a stale frame.
//
// The uv is v-flipped (see the file header): the image top (v=0) lands at the
// window top (NDC y=+1).
const char* const BLIT_VS =
    "attribute vec2 in_pos;   /* NDC, [-1, 1] */\n"
    "attribute vec2 in_uv;\n"
    "varying vec2 v_uv;\n"
    "void main() {\n"
    "    v_uv = in_uv;\n"
    "    gl_Position = vec4(in_pos, 0.0, 1.0);\n"
    "}\n";

const char* const BLIT_FS =
    "precision mediump float;\n"
    "varying vec2 v_uv;\n"
    "uniform sampler2D s_tex;\n"
    "void main() { gl_FragColor = vec4(texture2D(s_tex, v_uv).rgb, 1.0); }\n";

// C1 is current. Compiles a shader; warns and returns 0 on failure (the
// caller then skips the blit — the window keeps showing the clear color).
GLuint compileShader(GLenum type, const char* src) {
    GLuint sh = glCreateShader(type);
    glShaderSource(sh, 1, &src, NULL);
    glCompileShader(sh);
    GLint ok = 0;
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512];
        glGetShaderInfoLog(sh, sizeof log, NULL, log);
        g_warning("blit shader compile failed: %s", log);
        glDeleteShader(sh);
        return 0;
    }
    return sh;
}

}  // namespace

// ---------------------------------------------------------------------------
// the backend's implementation
// ---------------------------------------------------------------------------
struct GTK4DisplayBackend::Impl {
    // The C1 (the area's natural GLES2 context, created by GDK) state: the
    // scene texture name is persistent; each frame's dma-buf is imported as an
    // EGLImage and re-targeted onto it (see onRender).
    struct GLRes {
        bool ready = false;
        EGLDisplay display = EGL_NO_DISPLAY;
        EGLContext areaCtx = EGL_NO_CONTEXT;
        GLuint sceneTex = 0;                   // the persistent scene texture name
        EGLImage currentImage = EGL_NO_IMAGE;  // the frame bound to sceneTex
        // The full-frame blit pipeline (built in C1). GLES2 has no VAO objects
        // (they are GLES 3.0 core / OES_vertex_array_object), so the vertex
        // attributes live in the context's default (global) vertex state — C1
        // belongs to this backend alone, so that is safe.
        GLuint blitProg = 0;
        GLuint blitVbo = 0;
        GLint blitPosLoc = -1;
        GLint blitUvLoc = -1;
        GLint blitTexLoc = -1;
    };

    std::shared_ptr<DisplayContentsHandler> contents;
    std::shared_ptr<purist::input::KeyboardHandler> keyboardHandler;
    // The stateless platform-neutral Keyboard the backend forwards its GDK key
    // events through (handlers that don't care about the device ignore it).
    purist::input::Keyboard keyboard;

    GtkWidget* win = nullptr;
    GtkWidget* area = nullptr;
    GtkWidget* header = nullptr;
    GtkEventController* keyCtrl = nullptr;
    GtkEventController* focusCtrl = nullptr;
    GdkFrameClock* frameClock = nullptr;

    // The GLib main-context integration. The default context is used (GDK
    // registers its display sources there); it is acquired once here and held
    // for the backend's whole life (getEventHandles does the prepare/query half
    // and processFd runs g_main_context_iteration; nested GDK acquires are
    // refcounted).
    GMainContext* context = nullptr;
    bool contextOwned = false;
    std::vector<EventHandle> handles;     // the last getEventHandles() result
    int pollTimeoutMs = -1;               // the last query()'s timeout (-1 = none)

    // Keyvals currently held down: the system's key auto-repeat re-fires
    // "key-pressed" while a key is down, but only the first press is a fresh
    // press (repeat == false); the game implements its own key repeater.
    std::unordered_set<guint> heldKeys;
    bool quitRequested = false;           // the window's close button was hit

    guint framePumpSourceId = 0;
    guint resizeTestSourceId = 0;

    std::shared_ptr<GTK4Display> display;
    std::shared_ptr<TargetSurface> target;

    GLRes gl;
    bool shutdownDone = false;

    Impl(std::shared_ptr<DisplayContentsHandler> contents,
         std::shared_ptr<purist::input::KeyboardHandler> keyboardHandler)
        : contents(std::move(contents)), keyboardHandler(std::move(keyboardHandler)) {}

    // Builds the window, negotiates the mode, pumps until realized and starts
    // the frame pump. Throws on failure (after the caller shuts the partial
    // setup down).
    void init();
    // Tears everything down (idempotent): removes the timers, ends the frame
    // clock update, destroys the GL objects, removes the controllers, destroys
    // the window and releases the main context.
    void shutdown();

    // Drives the main context until the deadline (used to pump the window to
    // realized before the event loop takes over).
    void pumpEvents(double timeoutSec);
    void pumpUntilRealized();

    // Offers the single default mode and lets the contents handler choose (it
    // may propose a custom window size); returns the chosen mode.
    std::shared_ptr<Mode> negotiateMode();

    // Grabs the area's context (C1) and builds the blit pipeline + the
    // persistent scene texture. Called once after the area is realized; throws
    // std::runtime_error when the context is not EGL or dma-buf import is
    // unavailable (the caller shuts down and rethrows).
    void setupGL();
    // C1 is current. Builds the blit program + VAO/VBO once.
    void blitBuild();
    // C1 is current. Imports the dma-buf (fd, modifier, pitch — RGBA8, w x h)
    // as an EGLImage. DRM_FORMAT_ABGR8888: the fourcc names list the channels
    // MSB to LSB, so the little-endian memory layout is [R, G, B, A] —
    // byte-identical to the overlay's VK_FORMAT_R8G8B8A8_UNORM image. The
    // modifier/pitch describe the exporter's layout: 0 + row pitch for the
    // LINEAR images most vendors export, NVIDIA's block-linear modifier + a
    // synthetic pitch for NVIDIA (its GL importer refuses pitch-linear dma-bufs;
    // see the overlay's kNvidiaDmaBufModifier). The caller keeps ownership of
    // the fd in both outcomes (the image pins the GEM object by handle, not the
    // fd) and must close it after this returns.
    EGLImage importDmaBuf(int32_t fd, uint64_t modifier, uint32_t pitch,
                          uint32_t w, uint32_t h);
};

// ---------------------------------------------------------------------------
// the GLib / GDK callbacks (C linkage through G_CALLBACK; they cast the
// user_data back to the backend's Impl).
// ---------------------------------------------------------------------------
namespace {

// The window lost focus: the key-ups of still-held keys are not guaranteed to
// arrive — flush them so the game's "held" state cannot go stale.
void onFocusOut(GtkEventControllerFocus* ctrl, gpointer user) {
    (void)ctrl;
    auto* self = static_cast<GTK4DisplayBackend::Impl*>(user);
    if (self->keyboardHandler != nullptr) {
        purist::input::Modifiers mods;  // no modifier state is reported on focus-out
        purist::input::Leds leds;       // GDK does not expose the LED state
        for (guint keyval : self->heldKeys)
            self->keyboardHandler->onKeyRelease(self->keyboard, keyval, 0, mods, leds);
    }
    self->heldKeys.clear();
}

// The window's close button: block the raw close (return TRUE) and ask the
// event loop to stop (shouldQuit); the destructor performs the clean shutdown.
gboolean onCloseRequest(GtkWindow* win, gpointer user) {
    (void)win;
    auto* self = static_cast<GTK4DisplayBackend::Impl*>(user);
    self->quitRequested = true;
    return TRUE;
}

gboolean onKeyPressed(GtkEventControllerKey* ctrl, guint keyval, guint code,
                      GdkModifierType state, gpointer user) {
    (void)ctrl;
    auto* self = static_cast<GTK4DisplayBackend::Impl*>(user);
    // Consume every key event so GTK doesn't beep on unmapped keys; the
    // frontend maps the keyval (an xkb keysym) itself.
    if (self->keyboardHandler != nullptr) {
        purist::input::Modifiers mods;
        mods.ctrl = (state & GDK_CONTROL_MASK) != 0;
        mods.alt = (state & GDK_ALT_MASK) != 0;
        mods.shift = (state & GDK_SHIFT_MASK) != 0;
        purist::input::Leds leds;  // GDK does not expose the LED state
        // insert() reports whether the keyval was new: the system's auto-repeat
        // re-fires this for a key that is already down — only the first press is
        // a fresh press (repeat == false).
        bool repeat = !self->heldKeys.insert(keyval).second;
        self->keyboardHandler->onKeyPress(self->keyboard, keyval, (purist::input::RawCode)code,
                                          mods, leds, repeat);
    } else {
        self->heldKeys.insert(keyval);
    }
    return TRUE;
}

gboolean onKeyReleased(GtkEventControllerKey* ctrl, guint keyval, guint code,
                       GdkModifierType state, gpointer user) {
    (void)ctrl; (void)code; (void)state;
    auto* self = static_cast<GTK4DisplayBackend::Impl*>(user);
    if (self->keyboardHandler != nullptr) {
        purist::input::Modifiers mods;
        mods.ctrl = (state & GDK_CONTROL_MASK) != 0;
        mods.alt = (state & GDK_ALT_MASK) != 0;
        mods.shift = (state & GDK_SHIFT_MASK) != 0;
        purist::input::Leds leds;
        if (self->heldKeys.erase(keyval) != 0)
            self->keyboardHandler->onKeyRelease(self->keyboard, keyval, 0, mods, leds);
    } else {
        self->heldKeys.erase(keyval);
    }
    return TRUE;
}

// TEMP-TEST: TETRIS_RESIZE_TEST grows the window 640->1240 in steps (like a
// drag), releases the constraint, then maximizes (big grow) and unmaximizes
// (big shrink back) to exercise both directions. (Flagged for later removal.)
gboolean resizeTestTick(gpointer user) {
    (void)user;
    static int step = 0;
    auto* self = static_cast<GTK4DisplayBackend::Impl*>(user);
    GtkWindow* win = GTK_WINDOW(self->win);
    switch (step) {
        case 24:
            gtk_widget_set_size_request(GTK_WIDGET(win), -1, -1);  // release the constraint
            break;
        case 25:
            gtk_window_maximize(win);                  // big grow
            break;
        case 27:
            gtk_window_unmaximize(win);                // big shrink
            break;
        default:
            if (step < 24) {
                const int t = step * 600 / 23;
                gtk_widget_set_size_request(GTK_WIDGET(win), 640 + t, 640 + t);
            }
            break;
    }
    step++;
    if (step <= 28)
        return G_SOURCE_CONTINUE;
    // Self-destroying: clear the id so shutdown() doesn't g_source_remove() a
    // dead source (GLib logs a critical for unknown ids).
    self->resizeTestSourceId = 0;
    return G_SOURCE_REMOVE;
}

// Frame pump: GtkGLArea emits "render" only when the widget is drawn, and a
// static scene never invalidates itself (queue_draw *during* the snapshot does
// not schedule the next frame on GTK 4.18 / GNOME Shell). A short timer keeps
// the area invalidated, so the frame clock ticks continuously; the actual
// pacing is the compositor's (the render callback runs once per displayed
// frame, and the game uses the real dt).
gboolean framePumpTick(gpointer user) {
    auto* self = static_cast<GTK4DisplayBackend::Impl*>(user);
    if (self->area != nullptr) {
        gtk_widget_queue_draw(self->area);
        // queue_draw's draw_needed walk bails out when an ancestor is already
        // invalidated, and nothing re-requests a frame after a paint (the scene
        // is static), so the idle frame clock starves and the window freezes.
        // queue_render on the window's surface is the robust re-request: it sets
        // the surface update area and schedules the paint phase on the frame
        // clock directly (public API, both backends).
        GtkNative* native = GTK_NATIVE(self->win);
        if (native != nullptr) {
            GdkSurface* surface = gtk_native_get_surface(native);
            if (surface != NULL) gdk_surface_queue_render(surface);
        }
    }
    return G_SOURCE_CONTINUE;
}

// The render callback — the whole present path (see the file header).
gboolean onRender(GtkGLArea* area, GdkGLContext* context, gpointer user) {
    (void)area; (void)context;
    auto* self = static_cast<GTK4DisplayBackend::Impl*>(user);
    if (!self->gl.ready) return TRUE;

    // C1 is current (GTK made it so before emitting "render"); the area's FBO
    // is bound (attach_buffers).
    const int scale = gtk_widget_get_scale_factor(self->area);
    // gtk_widget_get_width/height return -1 before the first allocation.
    const int aw = gtk_widget_get_width(self->area);
    const int ah = gtk_widget_get_height(self->area);
    if (aw <= 0 || ah <= 0) return TRUE;
    const uint32_t w = (uint32_t)aw * (uint32_t)scale;
    const uint32_t h = (uint32_t)ah * (uint32_t)scale;

    // 1) The previous frame's blit read the scene texture (the imported
    //    EGLImage); flush it (glFinish() flushes the FBO) so the image can be
    //    re-targeted and destroyed without a GPU use-after-free.
    glFinish();

    // 2) Drive the contents: the frontend updates the game and renders the
    //    scene (Skia, Vulkan, offscreen) + flushes+submits it.
    if (self->contents != nullptr)
        self->contents->drawIntoBuffer(self->display, self->target);

    // 3) Consume the presented frame: import the new dma-buf into the scene
    //    texture. The previous frame's image is destroyed only once the new one
    //    is bound — on import failure the previous frame is kept and the blit
    //    below re-copies it (no flicker). Per EGL_EXT_image_dma_buf_import the
    //    client keeps ownership of the dma-buf fd across eglCreateImage (the
    //    image pins the GEM object by handle, not the fd), so the fd is closed
    //    here on both outcomes.
    PresentedFrame frame;
    if (self->contents != nullptr)
        frame = self->contents->takePresentedFrame();
    if (frame.dmaBufFd >= 0) {
        EGLImage img = self->importDmaBuf(frame.dmaBufFd, frame.modifier, frame.stride, w, h);
        ::close(frame.dmaBufFd);
        if (img != EGL_NO_IMAGE) {
            glBindTexture(GL_TEXTURE_2D, self->gl.sceneTex);
            glEGLImageTargetTexture2DOES(GL_TEXTURE_2D, (GLeglImageOES)img);
            glBindTexture(GL_TEXTURE_2D, 0);
            // The scene texture now reads the new image; the previous one is
            // no longer read (glFinish above) — destroy it. (It holds only a
            // GEM-handle reference to the buffer; its fd was closed at import.)
            if (self->gl.currentImage != EGL_NO_IMAGE)
                eglDestroyImage(self->gl.display, self->gl.currentImage);
            self->gl.currentImage = img;
        } else {
            fprintf(stderr, "[GTK4] dma-buf import failed (error 0x%x); keeping the previous frame\n",
                    eglGetError());
        }
    }

    // 4) Present: clear the area's texture with the scene's background (covers
    //    a freshly exposed resize strip) and copy the scene texture full-frame,
    //    1:1.
    glViewport(0, 0, (GLsizei)w, (GLsizei)h);
    glClearColor(16.0f / 255.0f, 16.0f / 255.0f, 24.0f / 255.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    if (self->gl.currentImage != EGL_NO_IMAGE && self->gl.blitProg != 0) {
        glUseProgram(self->gl.blitProg);
        glActiveTexture(GL_TEXTURE0);
        glUniform1i(self->gl.blitTexLoc, 0);
        glBindTexture(GL_TEXTURE_2D, self->gl.sceneTex);
        glDrawArrays(GL_TRIANGLES, 0, 3);
    }

    return TRUE;  // we handled the draw
}

}  // namespace

// ---------------------------------------------------------------------------
// Impl
// ---------------------------------------------------------------------------
std::shared_ptr<Mode> GTK4DisplayBackend::Impl::negotiateMode() {
    // A windowed backend isn't fixed to a hardware mode: the modes list holds
    // exactly one mode — the default window size — with supportsCustom == true,
    // so the contents handler may propose its own size (the window is then
    // resized to it before it is mapped).
    std::shared_ptr<Mode> defaultMode = std::make_shared<GTK4Mode>(640, 640);
    std::list<std::shared_ptr<Mode>> modes;
    modes.push_back(defaultMode);
    if (contents == nullptr)
        return defaultMode;
    std::shared_ptr<Mode> chosen = contents->chooseMode(modes, true);
    if (chosen == nullptr)
        throw std::logic_error("chooseMode returned a null mode");
    return chosen;
}

void GTK4DisplayBackend::Impl::pumpEvents(double timeoutSec) {
    gint64 deadline = g_get_monotonic_time() + (gint64)(timeoutSec * 1e6);
    do {
        if (g_main_context_pending(context))
            g_main_context_iteration(context, FALSE);
        else
            g_usleep(1000);
    } while (g_get_monotonic_time() < deadline);
}

void GTK4DisplayBackend::Impl::pumpUntilRealized() {
    // Pump until the area is realized and has an allocation (the window maps
    // asynchronously on Wayland/X11). Up to ~1s, like libgamewindow.
    for (int i = 0; i < 200 &&
          (!gtk_widget_get_realized(area) || gtk_widget_get_height(area) == 0); i++)
        pumpEvents(0.005);
}

void GTK4DisplayBackend::Impl::init() {
    // adw_init() instead of gtk_init() (it calls gtk_init() itself): it ensures
    // the default AdwStyleManager, which tracks the system's light/dark color
    // scheme and restyles the app (titlebar included) live as it changes.
    adw_init();

    // Acquire the default main context and hold it for the backend's life: the
    // event loop's getEventHandles() (prepare/query) and processFd()
    // (g_main_context_iteration) all require ownership. (Single-threaded: the
    // acquire always succeeds; nested GDK/GTK acquires during dispatch are
    // refcounted.)
    context = g_main_context_default();
    if (!g_main_context_acquire(context))
        throw std::runtime_error("couldn't acquire the GLib main context");
    contextOwned = true;

    // Pick the GSK renderer from the display type, before GSK picks one: the
    // GL-based GSK renderers resize the GL area's texture on their own schedule
    // (flicker under X11/Mutter); "cairo" composites synchronously (X11),
    // "vulkan" on Wayland.
    GdkDisplay* gdkDisplay = gdk_display_get_default();
    if (gdkDisplay != NULL) {
        const char* backendType = G_OBJECT_TYPE_NAME(gdkDisplay);
        // An explicit GSK_RENDERER in the environment wins (test hook).
        if (g_getenv("GSK_RENDERER") == NULL) {
            if (g_strcmp0(backendType, "GdkWaylandDisplay") == 0) {
                g_setenv("GSK_RENDERER", "vulkan", TRUE);
            } else if (g_strcmp0(backendType, "GdkX11Display") == 0) {
                g_setenv("GSK_RENDERER", "cairo", TRUE);
            }
        }
    }

    // Negotiate the window size *before* mapping: offer the single default mode
    // and let the contents handler propose a custom size.
    std::shared_ptr<Mode> mode = negotiateMode();
    display = std::make_shared<GTK4Display>();
    display->setMode(mode);

    win = gtk_window_new();
    // The app names the window through the contents handler (title()); an
    // empty title leaves the window untitled (GTK4 never sets the program
    // name itself — g_get_prgname() stays NULL unless the app sets it).
    const std::string title = contents->title();
    if (!title.empty())
        gtk_window_set_title(GTK_WINDOW(win), title.c_str());
    gtk_window_set_default_size(GTK_WINDOW(win), (int)mode->getWidth(), (int)mode->getHeight());

    // An AdwHeaderBar (libadwaita's titlebar widget — a plain GtkWidget subclass
    // since libadwaita 1.7, NOT a GtkHeaderBar) as the titlebar makes this
    // window CSD: the compositor draws no server-side decoration at all, and the
    // usual window controls are drawn by GTK itself. Both X11/Wayland.
    header = adw_header_bar_new();
    gtk_window_set_titlebar(GTK_WINDOW(win), header);

    area = gtk_gl_area_new();
    // The area's natural context: GLES 2.0 (on some GPUs — e.g. NVIDIA — an
    // on-screen 3D context that is not GLESv2 flickers). The blit pipeline is
    // GLES2-core (VAO/VBO, one oversized triangle, a 1:1 texture copy).
    gtk_gl_area_set_allowed_apis(GTK_GL_AREA(area), GDK_GL_API_GLES);
    gtk_gl_area_set_required_version(GTK_GL_AREA(area), 2, 0);
    gtk_widget_set_focusable(area, TRUE);
    g_signal_connect(area, "render", G_CALLBACK(onRender), this);
    gtk_window_set_child(GTK_WINDOW(win), area);

    target = std::make_shared<GTK4TargetSurface>(area);

    // The window background shows for a moment before the first frame is
    // painted. Match the renderer's clear color (0x101018) so the transient gap
    // is seamless.
    GtkCssProvider* cssProvider = gtk_css_provider_new();
    gtk_css_provider_load_from_string(cssProvider, "window { background: #101018; }");
    gtk_style_context_add_provider_for_display(
        gdk_display_get_default(), GTK_STYLE_PROVIDER(cssProvider),
        GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(cssProvider);

    // GTK4 widgets do NOT own event controllers: keep our references alive for
    // the window's lifetime and remove them in shutdown() before destroy.
    keyCtrl = gtk_event_controller_key_new();
    g_signal_connect(keyCtrl, "key-pressed", G_CALLBACK(onKeyPressed), this);
    g_signal_connect(keyCtrl, "key-released", G_CALLBACK(onKeyReleased), this);
    gtk_widget_add_controller(win, keyCtrl);

    focusCtrl = gtk_event_controller_focus_new();
    // GtkEventControllerFocus emits "enter"/"leave" (GTK4) — not "focus-out".
    g_signal_connect(focusCtrl, "leave", G_CALLBACK(onFocusOut), this);
    gtk_widget_add_controller(win, focusCtrl);

    g_signal_connect(win, "close-request", G_CALLBACK(onCloseRequest), this);

    gtk_window_present(GTK_WINDOW(win));
    gtk_widget_grab_focus(area);

    // Pump until the area is realized and has an allocation.
    pumpUntilRealized();

    // Continuous animation: the documented way to keep the compositor-paced
    // frame clock running is gdk_frame_clock_begin_updating() on the surface's
    // frame clock. Without it, the idle frame clock stops requesting frames once
    // the scene goes static, the widget is never redrawn, and the GL area's
    // "render" signal stops firing — the game freezes even though every
    // per-frame call is fast (the "~1fps" bug). begin_updating keeps a frame
    // requested every display refresh until a matching end_updating (shutdown).
    {
        GtkNative* native = GTK_NATIVE(win);
        if (native != nullptr) {
            GdkSurface* surface = gtk_native_get_surface(native);
            if (surface != nullptr) {
                frameClock = gdk_surface_get_frame_clock(surface);
                if (frameClock != nullptr)
                    gdk_frame_clock_begin_updating(frameClock);
            }
        }
    }

    if (g_getenv("TETRIS_RESIZE_TEST"))
        resizeTestSourceId = g_timeout_add(100, resizeTestTick, this);

    // The continuous frame pump (see framePumpTick).
    framePumpSourceId = g_timeout_add(16, framePumpTick, this);

    setupGL();

    // Kick the frame loop: the first "render" may have fired before the GL
    // setup was ready (and returned early), so invalidate once more.
    gtk_widget_queue_draw(area);
}

void GTK4DisplayBackend::Impl::shutdown() {
    if (shutdownDone)
        return;
    shutdownDone = true;

    // Remove the timers (the resize test zeroes its own id when it
    // self-destroys, so only the frame pump is ever removed here).
    if (framePumpSourceId != 0) {
        g_source_remove(framePumpSourceId);
        framePumpSourceId = 0;
    }
    if (resizeTestSourceId != 0) {
        g_source_remove(resizeTestSourceId);
        resizeTestSourceId = 0;
    }

    if (frameClock != nullptr) {
        gdk_frame_clock_end_updating(frameClock);
        frameClock = nullptr;
    }

    if (gl.ready) {
        // C1 current for the objects it owns (scene texture, blit pipeline, the
        // imported frame image).
        if (eglGetCurrentContext() != gl.areaCtx)
            eglMakeCurrent(gl.display, EGL_NO_SURFACE, EGL_NO_SURFACE, gl.areaCtx);
        if (gl.currentImage != EGL_NO_IMAGE) {
            eglDestroyImage(gl.display, gl.currentImage);
            gl.currentImage = EGL_NO_IMAGE;
        }
        if (gl.sceneTex != 0) {
            glDeleteTextures(1, &gl.sceneTex);
            gl.sceneTex = 0;
        }
        if (gl.blitProg != 0) {
            glDeleteProgram(gl.blitProg);
            gl.blitProg = 0;
        }
        if (gl.blitVbo != 0) {
            glDeleteBuffers(1, &gl.blitVbo);
            gl.blitVbo = 0;
        }
        // Release C1: it is GDK's (the area's natural context) — leaving it
        // current on this thread after the window is gone would surprise any
        // later GL user.
        eglMakeCurrent(EGL_NO_DISPLAY, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        gl.ready = false;
    }

    if (win != nullptr) {
        // The widget does not own the controller (it is not ref'd on add);
        // gtk_widget_remove_controller() performs the final unref, so we must
        // not unref it again. It must be detached before the window is finalized
        // (gtk_widget_finalize asserts no controllers remain).
        if (keyCtrl != nullptr) {
            gtk_widget_remove_controller(win, keyCtrl);
            keyCtrl = nullptr;
        }
        if (focusCtrl != nullptr) {
            gtk_widget_remove_controller(win, focusCtrl);
            focusCtrl = nullptr;
        }
        gtk_window_destroy(GTK_WINDOW(win));
        win = nullptr;
        area = nullptr;
        header = nullptr;
    }

    target.reset();
    display.reset();

    if (contextOwned) {
        g_main_context_release(context);
        contextOwned = false;
    }
}

void GTK4DisplayBackend::Impl::blitBuild() {
    if (gl.blitProg != 0) return;

    GLuint vs = compileShader(GL_VERTEX_SHADER, BLIT_VS);
    GLuint fs = compileShader(GL_FRAGMENT_SHADER, BLIT_FS);
    if (vs == 0 || fs == 0) {
        // compileShader warned already; without a program the blit is skipped
        // (the window keeps showing the clear color).
        if (vs != 0) glDeleteShader(vs);
        if (fs != 0) glDeleteShader(fs);
        return;
    }

    gl.blitProg = glCreateProgram();
    glAttachShader(gl.blitProg, vs);
    glAttachShader(gl.blitProg, fs);
    glLinkProgram(gl.blitProg);

    GLint linked = 0;
    glGetProgramiv(gl.blitProg, GL_LINK_STATUS, &linked);
    if (!linked) {
        char log[512];
        glGetProgramInfoLog(gl.blitProg, sizeof log, NULL, log);
        g_warning("blit program link failed: %s", log);
        glDeleteProgram(gl.blitProg);
        gl.blitProg = 0;
        glDeleteShader(vs);
        glDeleteShader(fs);
        return;
    }
    glDeleteShader(vs);
    glDeleteShader(fs);
    gl.blitTexLoc = glGetUniformLocation(gl.blitProg, "s_tex");
    // The linker assigns the attribute locations; query them rather than
    // assuming the declaration order.
    gl.blitPosLoc = glGetAttribLocation(gl.blitProg, "in_pos");
    gl.blitUvLoc = glGetAttribLocation(gl.blitProg, "in_uv");

    // One triangle covering the viewport (uv overscans to 2; CLAMP_TO_EDGE makes
    // the edge texels repeat, so no seam). v is flipped: the image top (v=0)
    // lands at the window top (NDC y=+1).
    //
    // GLES2 has no VAO objects (GLES 3.0 core / OES_vertex_array_object): the
    // vertex attributes go into the context's default (global) vertex state.
    // C1 belongs to this backend alone, so that state is ours for the whole run
    // (set up once here; the render callback only binds the program and the
    // texture).
    const GLfloat verts[12] = {
        -1.0f, -1.0f, 0.0f, 1.0f,
         3.0f, -1.0f, 2.0f, 1.0f,
        -1.0f,  3.0f, 0.0f, -1.0f,
    };
    const GLsizei stride = 2 * 2 * sizeof(GLfloat);
    glGenBuffers(1, &gl.blitVbo);
    glBindBuffer(GL_ARRAY_BUFFER, gl.blitVbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof verts, verts, GL_STATIC_DRAW);
    if (gl.blitPosLoc >= 0) {
        glEnableVertexAttribArray(gl.blitPosLoc);
        glVertexAttribPointer(gl.blitPosLoc, 2, GL_FLOAT, GL_FALSE, stride, (void*)0);
    }
    if (gl.blitUvLoc >= 0) {
        glEnableVertexAttribArray(gl.blitUvLoc);
        glVertexAttribPointer(gl.blitUvLoc, 2, GL_FLOAT, GL_FALSE, stride, (void*)(2 * sizeof(GLfloat)));
    }
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

void GTK4DisplayBackend::Impl::setupGL() {
    gtk_gl_area_make_current(GTK_GL_AREA(area));
    GError* err = gtk_gl_area_get_error(GTK_GL_AREA(area));
    if (err != NULL) {
        g_warning("GL area realize error: %s", err->message);
        g_clear_error(&err);
        throw std::runtime_error("the GTK GL area could not be realized");
    }

    // The dma-buf import (eglCreateImage + glEGLImageTargetTexture2DOES) needs
    // an EGL context. GDK creates the area's context with GLX when the X11
    // server has no usable EGL — fail loudly in that case.
    EGLContext c1 = eglGetCurrentContext();
    if (c1 == EGL_NO_CONTEXT) {
        fprintf(stderr,
            "[GTK4] FATAL: the GTK GL context is not EGL (GLX fallback on this"
            " X11 server). The dma-buf frame import requires an EGL context;\n"
            "import into a GLX context is not possible.\n");
        throw std::runtime_error("the GTK GL context is not EGL (GLX fallback); dma-buf import needs EGL");
    }

    gl.display = eglGetCurrentDisplay();
    gl.areaCtx = c1;

    // The display must be able to import dma-bufs (Mesa: the DRI2 driver).
    const char* exts = eglQueryString(gl.display, EGL_EXTENSIONS);
    if (exts == nullptr || strstr(exts, "EGL_EXT_image_dma_buf_import") == nullptr) {
        fprintf(stderr,
            "[GTK4] FATAL: the EGL display lacks EGL_EXT_image_dma_buf_import"
            " (needed to import the renderer's Vulkan frames as dma-bufs).\n");
        throw std::runtime_error("the EGL display lacks EGL_EXT_image_dma_buf_import");
    }

    // The persistent scene texture name. Its storage is re-targeted every frame
    // with glEGLImageTargetTexture2DOES (the imported dma-buf — no glTexImage2D,
    // the storage IS the imported buffer); the parameters are set once and
    // survive the re-target.
    glGenTextures(1, &gl.sceneTex);
    glBindTexture(GL_TEXTURE_2D, gl.sceneTex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);

    // The blit pipeline (C1).
    blitBuild();
    gl.ready = true;
}

EGLImage GTK4DisplayBackend::Impl::importDmaBuf(int32_t fd, uint64_t modifier, uint32_t pitch,
                                                uint32_t w, uint32_t h) {
    const EGLAttrib attrs[] = {
        EGL_WIDTH, (EGLAttrib)w,
        EGL_HEIGHT, (EGLAttrib)h,
        EGL_LINUX_DRM_FOURCC_EXT, (EGLAttrib)DRM_FORMAT_ABGR8888,
        EGL_DMA_BUF_PLANE0_FD_EXT, (EGLAttrib)fd,
        EGL_DMA_BUF_PLANE0_OFFSET_EXT, 0,
        EGL_DMA_BUF_PLANE0_PITCH_EXT, (EGLAttrib)pitch,
        EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT, (EGLAttrib)(modifier & 0xffffffffu),
        EGL_DMA_BUF_PLANE0_MODIFIER_HI_EXT, (EGLAttrib)(modifier >> 32),
        EGL_NONE,
    };
    // eglCreateImage (core EGL 1.5) — the KHR alias is not a separate exported
    // symbol in Mesa's libEGL.
    return eglCreateImage(gl.display, EGL_NO_CONTEXT, EGL_LINUX_DMA_BUF_EXT, NULL, attrs);
}

// ---------------------------------------------------------------------------
// GTK4Mode / GTK4Display
// ---------------------------------------------------------------------------
const Mode& GTK4Display::getMode() const {
    return *mode;
}

void GTK4Display::setMode(std::shared_ptr<Mode> mode) {
    this->mode = std::move(mode);
}

// ---------------------------------------------------------------------------
// GTK4DisplayBackend
// ---------------------------------------------------------------------------
GTK4DisplayBackend::GTK4DisplayBackend(std::shared_ptr<DisplayContentsHandler> contents,
                                       std::shared_ptr<purist::input::KeyboardHandler> keyboardHandler)
    : impl(std::make_unique<Impl>(std::move(contents), std::move(keyboardHandler))) {
    try {
        impl->init();
    } catch (...) {
        impl->shutdown();
        throw;
    }
}

GTK4DisplayBackend::~GTK4DisplayBackend() {
    impl->shutdown();
}

DisplayPlatform GTK4DisplayBackend::getPlatform() const {
    return DisplayPlatform::WindowGTK4;
}

GraphicsBackend GTK4DisplayBackend::getBackend() const {
    // WindowGTK4 supports the Vulkan graphics backend only (the scene is
    // rendered offscreen by the Vulkan Skia overlay and presented as a dma-buf
    // in the window's GL area); Raster on GTK4 is deferred.
    return GraphicsBackend::Vulkan;
}

std::vector<std::shared_ptr<Display>> GTK4DisplayBackend::getDisplays() const {
    return { impl->display };
}

std::vector<EventHandle> GTK4DisplayBackend::getEventHandles() {
    // The split half of GLib's iterate cycle: prepare (recompute the timeout and
    // mark deadline-ready sources) + query (the pollfds and the poll timeout).
    GMainContext* ctx = impl->context;
    gint maxPriority = 0;
    g_main_context_prepare(ctx, &maxPriority);

    gint timeoutMs = 0;
    gint n = g_main_context_query(ctx, maxPriority, &timeoutMs, nullptr, 0);
    std::vector<GPollFD> pollfds(n > 0 ? (size_t)n : 0);
    if (n > 0)
        n = g_main_context_query(ctx, maxPriority, &timeoutMs, pollfds.data(), n);

    // query's timeout is in milliseconds: -1 = no pending deadline, 0 = a source
    // is ready (poll must not block), T > 0 = ms until the next deadline.
    impl->pollTimeoutMs = (timeoutMs < 0) ? -1 : (int)timeoutMs;

    impl->handles.resize(n > 0 ? (size_t)n : 0);
    for (gint i = 0; i < n; i++) {
        // GPollFD { gint fd; gushort events; gushort revents } has the same
        // layout as pollfd; copy field by field (revents is filled by poll()).
        impl->handles[i].fd = pollfds[i].fd;
        impl->handles[i].events = (short)pollfds[i].events;
        impl->handles[i].revents = 0;
    }
    return impl->handles;
}

void GTK4DisplayBackend::processFd(std::vector<EventHandle>::iterator& iter) {
    // Dispatch GLib's full (non-blocking) iterate cycle here — libgamewindow's
    // proven uiPumpEvents path. The event loop's poll() (on the handles
    // getEventHandles() returned) only paces the wake-up; this call re-queries
    // the context and dispatches whatever is ready (the GDK fds, timer
    // deadlines). The split check/dispatch cycle — handing poll()'s revents to
    // g_main_context_check() — dispatched the timers but never re-fired the GL
    // area's "render" signal: GTK4's frame-clock paint phase needs the whole
    // cycle, which GLib owns end to end.
    g_main_context_iteration(impl->context, FALSE);
    // Consume exactly the handles getEventHandles() returned.
    iter += (gint)impl->handles.size();
}

void GTK4DisplayBackend::updateHardware() {
    // No-op: the window size is read live from the GL area each frame, so there
    // is no hardware configuration to refresh.
}

int GTK4DisplayBackend::getPollTimeout() {
    // The GLib main context's next timer deadline (the frame pump), so the event
    // loop's poll() wakes up in time; -1 when GLib has no timeout.
    return impl->pollTimeoutMs;
}

bool GTK4DisplayBackend::shouldQuit() {
    return impl->quitRequested;
}

}  // namespace purist::graphics
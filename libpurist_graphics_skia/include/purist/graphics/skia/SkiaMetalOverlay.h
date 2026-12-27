// ============================================================================
//  The Metal Skia overlay (macOS).
//  ---------------------------------------------------------------------------
//  A port of libgamewindow's cocoa renderer (platform/cocoa/renderer.mm):
//  Skia renders into the CAMetalLayer's next drawable (triple-buffered),
//  wrapped as the render surface (kTopLeft / kBGRA_8888 / sRGB), and the
//  frame is presented by committing a command buffer after Skia's draw
//  command buffer on the serial queue. The WindowCocoa display backend owns
//  the NSWindow + the CAMetalLayer (created and installed on the MAIN thread
//  before the window is shown — see WindowCocoa.mm's metaltest3 note); this
//  overlay runs entirely on the GAME thread and only picks the layer up.
//
//  The synchronous-resize handshake lives here too (the renderer's
//  platformSyncPresent / uiPresentFrame roles): on a synchronous resize frame
//  the game thread hands the frame's drawable to the UI thread (which presents
//  it inside the resize CATransaction, so the new-size content and the window's
//  new bounds commit in the same refresh) and waits for the present to be
//  committed; every wait is bounded, so a stall drops a frame, it never wedges
//  a thread. The full-screen transition's freeze gate (g_fsPhase, defined in
//  WindowCocoa.mm) drops the FREE-RUNNING frames while the transition animates
//  (the pump-driven synchronous repaints render through it instead).
//
//  The screenshot capture is a blit readback from the drawable kept for the
//  frame (m_shotDrawable) into a shared buffer — deliberately OUTSIDE Skia's
//  readPixels (a readPixels failure on a drawable render target abandons the
//  whole GrDirectContext). The overlay hands the pixels over; the caller
//  (the frontend's Renderer::requestScreenShot) writes the BMP.
//
//  Lifecycle: the overlay is created uninited by createSkiaOverlay (the
//  DisplayContentsHandlerForSkia constructor runs before the WindowCocoa
//  backend — and its NSWindow/CAMetalLayer — exists). The backend adopts the
//  overlay's native handles through DisplayContentsHandler::
//  setNativeGraphicsContext (once, main thread, after the layer is installed
//  and before the window is shown); the game thread then builds the Metal
//  stack in init() (the command queue + the GrDirectContext over the layer's
//  device).
//
//  Threading: init / resize / prepareView / presentFrame / syncPresent /
//  readFramePixels / shutdown run on the GAME thread only; uiPresentFrame
//  runs on the UI (main) thread only. The handshake mutex guards the two
//  threads' shared state (m_syncReady / m_syncDone / the stashed drawable).
//
//  MRC: no -fobjc-arc anywhere in the tree — the +1/+0 balance of every
//  alloc/copy/retain property is managed explicitly in the .mm (the only
//  file that includes the Metal/Cocoa headers).
//
//  The header deliberately carries no Metal/Cocoa includes: the ObjC handles
//  are void* (the .mm bridges them), so the header also compiles on the
//  platforms that never build this overlay. Unlike the ANGLE overlay (which
//  the display backend adopts opaquely), the frontend drives this one
//  directly (its Renderer owns the frame flow), so the header is public.
// ============================================================================
#pragma once

#include <purist/graphics/skia/SkiaOverlay.h>

#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <vector>

namespace purist::graphics::skia {

class SkiaMetalOverlay : public SkiaOverlay {
public:
    SkiaMetalOverlay();
    ~SkiaMetalOverlay() override;

    // Forbidding object copying
    SkiaMetalOverlay(const SkiaMetalOverlay&) = delete;
    SkiaMetalOverlay& operator=(const SkiaMetalOverlay&) = delete;

    const sk_sp<SkSurface> getSkiaSurface() const override;
    const sk_sp<GrDirectContext> getSkiaContext() const override;

    SkiaEGLOverlay* asEGLOverlay() override { return nullptr; }
    SkiaRasterOverlay* asRasterOverlay() override { return nullptr; }
    SkiaVulkanOverlay* asVulkanOverlay() override { return nullptr; }
    SkiaMetalOverlay* asMetalOverlay() override { return this; }

    // The DisplayContentsHandler::setNativeGraphicsContext hook (the
    // WindowCocoa backend calls it ONCE — main thread, after the
    // CAMetalLayer is installed on the content view and before the window is
    // shown; there is no scene texture to re-point — the windowed backend's
    // size is read live):
    //   - device: the id<MTLDevice> the layer was created with (the overlay
    //     keeps its own retain until process exit, mirroring libgamewindow);
    //   - view: the NSView — the overlay derives its CAMetalLayer
    //     ([view layer]) and the NSWindow ([view window]) from there in
    //     init(), which runs on the GAME thread;
    //   - width/height: the content size in device pixels at adoption (the
    //     initial drawable size).
    // This only stores/retains the handles (no Metal work here — the game
    // thread's init() builds the stack). Called before init().
    void setNativeSceneView(void* device, void* view,
                            uint32_t width, uint32_t height);

    // --- the game thread's frame lifecycle (the frontend's Renderer drives
    // these in the libgamewindow renderer's fixed order) ---------------------

    // Build the Metal stack from the adopted handles (the renderer's
    // platformInit role): the command queue, the GrMtlBackendContext over the
    // layer's device + the queue, GrDirectContexts::MakeMetal. The CAMetalLayer
    // and the NSWindow are picked up here ([view layer] / [view window] —
    // this function runs on the game thread, so it only picks the layer up
    // and reads its device; it never creates or installs it). Returns false
    // when the adopted handles are missing / unusable or the stack fails to
    // build (each failure logged to stderr — mirroring libgamewindow's
    // platformInit).
    bool init();

    // The resize path (the renderer's platformResize role): keep the layer's
    // contentsScale in sync with the window and set the drawableSize (device
    // pixels). The Skia surface is per-frame (prepareView), so nothing else
    // happens here. Runs only when (w, h) differs from the last size (the
    // frontend calls it every frame; the overlay tracks the size itself —
    // the renderer's resize() role).
    void resize(uint32_t w, uint32_t h);

    // Per-frame view setup (the renderer's platformPrepareView role): the
    // freeze gate (a full-screen transition in flight drops the free-running
    // frame — see the file header), then acquire the next drawable
    // (triple-buffered) and wrap its texture as the render surface. When no
    // drawable is available the frame is skipped — the surface stays null and
    // the caller renders nothing (the last presented frame stays on screen).
    void prepareView();

    // After the draws (the caller has flushed the GrDirectContext): hand the
    // rendered frame to the presentation path (the renderer's
    // platformPresentFrame role). On a synchronous resize frame the drawable
    // is handed to the UI thread (stashed + notified) and the frame ends
    // there; otherwise the drawable is presented by committing a command
    // buffer after Skia's draws on the serial queue.
    void presentFrame();

    // Block until the frame submitted by the preceding flush has been
    // presented (the renderer's platformSyncPresent role): on a synchronous
    // resize frame, wait for the UI thread's present to be committed (its
    // side signals m_syncDone even when it gives up — a timeout here means
    // the UI thread is gone for good; the frame is dropped); otherwise commit
    // an empty command buffer and wait for IT (on the serial queue it
    // finishes after everything committed before it — the Metal 4 queue
    // class has no waitUntilCompleted: of its own).
    void syncPresent();

    // Mark the NEXT prepareView/presentFrame as a synchronous resize frame
    // (the UI thread is blocked waiting for exactly this frame to be
    // presented; the frame's present moves to the UI thread — uiPresentFrame).
    // Set by the application (game thread), consumed by the hooks of the same
    // frame (the renderer's setSyncResize role).
    void setSyncResize(bool sync) { m_syncResizeFrame = sync; }

    // Present the frame flushed by the preceding flush FROM THE CALLER (the
    // UI (main) thread — the renderer's uiPresentFrame role): wait (bounded,
    // 2 s) for the game thread to have flushed the synchronous frame (and
    // stashed its drawable), then present it tied to the caller's
    // CATransaction when no full-screen transition is in flight
    // (presentsWithTransaction — the "new-size content and new bounds in the
    // same refresh" flicker fix; restored to NO right after), and signal the
    // game thread (m_syncDone). When the renderer is not inited yet (the
    // game thread has not run init() — a resize racing the startup) the
    // handshake is completed without presenting (the frame is dropped).
    void uiPresentFrame();

    // Screenshot capture (the renderer's platformRequestScreenShot role,
    // minus the BMP write — the caller owns the file): blit the drawable
    // kept for the current frame (m_shotDrawable) into a shared buffer and
    // copy the pixels out (4 bytes per pixel, B G R A — the drawable's
    // MTLPixelFormatBGRA8Unorm). Fills *w / *h / *pixels; returns false when
    // no drawable / texture / buffer / command buffer is available or the
    // blit failed (the context keeps rendering — a failure here only fails
    // this one screenshot).
    bool readFramePixels(uint32_t* w, uint32_t* h, std::vector<uint8_t>* pixels);

    // Tear everything down (the frontend's Renderer::shutdown calls this on
    // the game thread, BEFORE main() destroys the display backend — the game
    // thread is joined first): release the render surface and the
    // GrDirectContext (the renderer's releaseContext role — the surface holds
    // backend views into the context's resources; the context's destructor
    // flushes the outstanding GPU work while the device is still alive),
    // then release the adopted device/view retains (the WindowCocoa backend's
    // contract — see WindowCocoa::Impl::shutdown's comment: the overlay holds
    // its own retains of the handles it adopted and releases them here, on
    // the game thread, BEFORE main() destroys the backend) and drop the MRC
    // handoffs — the drawables, the layer/window borrows and the queue — as
    // bare pointer drops, mirroring libgamewindow's platformShutdown (any
    // in-flight present command buffer keeps the queue and its drawable alive
    // until its handler runs; any leaked +1s live until process exit).
    // Idempotent; game thread only.
    void shutdown();

private:
    // The adopted native handles (the setNativeSceneView hook; void* so the
    // header stays free of the Metal/Cocoa headers — the .mm bridges them):
    //   m_device: the id<MTLDevice> (the overlay keeps its retain until
    //              process exit);
    //   m_view:   the NSView the CAMetalLayer is installed on;
    //   m_layer:  its CAMetalLayer ([view layer], derived in init());
    //   m_window: the NSWindow ([view window], derived in init()).
    // The queue is created in init() (newCommandQueue, +1).
    void* m_device = nullptr;
    void* m_view   = nullptr;
    void* m_layer  = nullptr;
    void* m_window = nullptr;
    void* m_queue  = nullptr;

    // The frame's drawables (the .mm casts them to id<CAMetalDrawable>):
    //   m_drawable:     the current frame's drawable (prepareView acquires
    //                   it, presentFrame hands it off and nils it);
    //   m_shotDrawable: this frame's drawable kept for the screenshot
    //                   readback (refreshed every prepareView);
    //   m_syncDrawable: the synchronous frame's drawable stashed for the UI
    //                   thread's present (handed off under m_syncMutex).
    void* m_drawable     = nullptr;
    void* m_shotDrawable = nullptr;
    void* m_syncDrawable = nullptr;

    sk_sp<GrDirectContext> m_gr = nullptr;
    sk_sp<SkSurface> m_surface = nullptr;

    // The frame buffer size as it currently is (the last resize; the surface
    // wrap uses it — the renderer's m_lastW/m_lastH).
    uint32_t m_lastW = 0, m_lastH = 0;
    // Set by setSyncResize() (game thread, before the synchronous frame's
    // draws) and consumed by the hooks of that same frame.
    bool m_syncResizeFrame = false;
    // The Metal stack is up (init() succeeded): uiPresentFrame completes the
    // handshake without presenting when it is not (a resize racing the
    // startup would otherwise block 2 s per pump).
    bool m_inited = false;

    // The synchronous-resize handshake (the game thread <-> the UI thread):
    //   m_syncReady:  the game thread has flushed the frame and stashed its
    //                 drawable (the UI thread may present it);
    //   m_syncDone:   the UI thread has committed the present (or given up —
    //                 its timeout signals this too); the game thread's
    //                 syncPresent waits for it, then drops the stashed
    //                 drawable.
    std::mutex m_syncMutex;
    std::condition_variable m_syncCv;
    bool m_syncReady = false;
    bool m_syncDone = false;
};

}  // namespace purist::graphics::skia
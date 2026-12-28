// The Metal Skia overlay (macOS) — implementation: the port of
// libgamewindow's cocoa renderer (platform/cocoa/renderer.mm).
//
// Presentation: the application flushes the draws (gr()->flushAndSubmit()) —
// on Metal the flush commits Skia's draw command buffer on the shared command
// queue — and presentFrame then commits a second, empty command buffer after
// it and presents the drawable from it (serial queue: it runs after the
// draws). syncPresent (the UI thread's synchronous repaint on resize) commits
// an empty command buffer and waits for it; the present may land marginally
// after the wait — the layer's PERMANENT ResizeAspect contents gravity makes
// a late present a centered, letterboxed fit of the previous frame (the
// window background fills the bars), never a corner-pinned one.
//
// macOS 26 / Metal 4: the command-queue class (AGXG17XFamilyCommandQueue)
// no longer implements addCompletedHandler: / waitUntilCompleted: — only
// command buffers do (verified at runtime on M5 Pro), so all completion
// sync goes through command buffers.
//
// The log strings ([tetris], [tetris][fs]) are kept VERBATIM from
// libgamewindow: docs/design/macos-metal-cocoa-resize.md and the macOS debug
// playbook quote them, and the Mac round correlates them against
// WindowCocoa.mm's log line-for-line.
#include <purist/graphics/skia/SkiaMetalOverlay.h>

#include <Cocoa/Cocoa.h>
#include <Metal/Metal.h>
#include <QuartzCore/CAMetalLayer.h>

#include <include/gpu/ganesh/GrDirectContext.h>
#include <include/gpu/ganesh/GrBackendSurface.h>
#include <include/gpu/ganesh/SkSurfaceGanesh.h>
#include <include/gpu/ganesh/mtl/GrMtlBackendContext.h>
#include <include/gpu/ganesh/mtl/GrMtlBackendSurface.h>
#include <include/gpu/ganesh/mtl/GrMtlDirectContext.h>

#include <include/core/SkCanvas.h>
#include <include/core/SkColorSpace.h>
#include <include/core/SkImageInfo.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

// The full-screen transition phase (0 none, 1 entering, 2 exiting; main
// thread) — DEFINED at global scope in WindowCocoa.mm (libpurist_graphics);
// extern-declared here for the freeze gate (prepareView) and the present tie
// (uiPresentFrame). Both libraries are always linked together in a macOS
// Metal build.
extern std::atomic<int> g_fsPhase;

namespace purist::graphics::skia {

SkiaMetalOverlay::SkiaMetalOverlay() = default;

SkiaMetalOverlay::~SkiaMetalOverlay() {
    // The render surface and the GrDirectContext hold backend views into /
    // submit outstanding GPU work on the platform device as they are
    // destroyed: drop them first (their destructors flush and sync while the
    // device is still alive), then the MRC handoffs. Idempotent — the
    // frontend's Renderer::shutdown already ran this on the game thread
    // (BEFORE main() destroys the display backend; the game thread is joined
    // first), so this second call is a no-op.
    shutdown();
}

const sk_sp<SkSurface> SkiaMetalOverlay::getSkiaSurface() const {
    return m_surface;
}

const sk_sp<GrDirectContext> SkiaMetalOverlay::getSkiaContext() const {
    return m_gr;
}

void SkiaMetalOverlay::setNativeSceneView(void* device, void* view,
                                          uint32_t width, uint32_t height) {
    // The windowed backend's size is read live (the frontend's resize()
    // drives the layer's drawableSize every frame): the adopted width/height
    // are informational only (the WindowCocoa backend already set the
    // initial drawableSize on the main thread, before the window was shown).
    (void)width;
    (void)height;

    // Adopt +1s of both handles (MRC: the .mm bridges the void* back to id;
    // the WindowCocoa backend's contract — see WindowCocoa::Impl::shutdown's
    // comment — is that the overlay releases them in its own shutdown, on
    // the game thread, BEFORE main() destroys the backend). The hook is
    // called ONCE on macOS (no scene texture to re-point), but the
    // release-then-adopt keeps it safe for a re-call (the generic
    // setNativeGraphicsContext contract). Messaging nil is a safe no-op.
    [(__bridge id)m_device release];
    m_device = (void*)[(__bridge id)device retain];
    [(__bridge id)m_view release];
    m_view = (void*)[(__bridge id)view retain];
}

bool SkiaMetalOverlay::init() {
    // Direct-presentation path: the adopted view (the setNativeSceneView
    // hook) IS the presentation target's content view; the offscreen fields
    // are unused on macOS. (The renderer's platformInit role.)
    NSView* view = (__bridge NSView*)m_view;
    if (view == nil) {
        fprintf(stderr, "[tetris] missing native view handle\n");
        return false;
    }

    // --- The CAMetalLayer: created and installed as the content view's
    // layer by the WindowCocoa backend on the MAIN thread, BEFORE the window
    // is shown. diag/metaltest3 (a per-variable bisection against a
    // known-green control window) proved that a layer which is (a) created
    // off the main thread or (b) installed from a dispatch_async main-queue
    // block is NEVER composited (the window stays dark). This function runs
    // on the game thread, so it only picks the layer up and reads its device;
    // it never creates or installs it.
    CAMetalLayer* layer = (CAMetalLayer*)[view layer];
    if (layer == nil || ![layer isKindOfClass:[CAMetalLayer class]]) {
        fprintf(stderr, "[tetris] content view has no CAMetalLayer "
                        "(Metal device missing at window creation?)\n");
        return false;
    }
    id<MTLDevice> device = [layer device];
    if (device == nil) {
        fprintf(stderr, "[tetris] CAMetalLayer has no Metal device\n");
        return false;
    }

    // --- Command queue. The GrMtlBackendContext below takes its own
    // references (released when it is destroyed at the end of this function)
    // and Ganesh takes its own (released with m_gr); the ivars keep one more
    // for the hooks (the queue's newCommandQueue +1 is never released — see
    // shutdown()).
    id<MTLCommandQueue> queue = [device newCommandQueue];
    if (queue == nil) {
        fprintf(stderr, "[tetris] MTLCommandQueue creation failed\n");
        return false;
    }
    m_layer = (void*)layer;          // borrowed: the view owns it (setLayer:)
    m_window = (void*)[view window]; // borrowed: WindowCocoa owns the window
    m_queue = (void*)queue;

    // The layer's properties (device, pixel format, contentsScale,
    // drawableSize in device pixels, vsync, constraint layout, the PERMANENT
    // ResizeAspect contents gravity, the window's colorspace) are all set in
    // WindowCocoa::Impl::init, where the layer is created and attached.
    // framebufferOnly stays NO (the default there): the screenshot readback
    // blits the drawable texture into a buffer, and Metal forbids blit
    // sources that are framebuffer-only.

    GrMtlBackendContext bc;
    bc.fDevice.retain((__bridge GrMTLHandle)device);
    bc.fQueue.retain((__bridge GrMTLHandle)queue);
    m_gr = GrDirectContexts::MakeMetal(bc);
    if (!m_gr) {
        fprintf(stderr, "[tetris] GrDirectContexts::MakeMetal failed\n");
        m_inited = false;
        return false;
    }
    m_inited = true;
    return true;
}

void SkiaMetalOverlay::shutdown() {
    // The render surface holds backend views into the context's resources:
    // drop it first, then the context (the renderer's releaseContext role —
    // the GrDirectContext's destructor finishes the work Skia submitted and
    // flushes/syncs the outstanding GPU work on the platform device, which
    // is still alive here). Any in-flight present command buffer still keeps
    // the queue and its drawable alive until its handler runs, so the refs
    // below can be dropped.
    m_surface.reset();
    m_gr.reset();

    // MRC handoffs — bare pointer drops (mirroring libgamewindow's
    // platformShutdown): the drawables' +1s (the shot/sync stashes), the
    // queue's newCommandQueue +1 and the layer/window borrows live until
    // process exit (harmless at shutdown — the layer recycles its drawables;
    // the in-flight command buffers hold what they need). A synchronous
    // resize that raced the shutdown may have left a drawable stashed for
    // the (now gone) UI present — drop it too.
    m_drawable = nullptr;
    m_shotDrawable = nullptr;
    m_syncDrawable = nullptr;
    m_layer = nullptr;
    m_window = nullptr;
    m_queue = nullptr;

    // The adopted handles (setNativeSceneView): release the +1s — the
    // WindowCocoa backend's contract (see WindowCocoa::Impl::shutdown's
    // comment: the game thread is joined BEFORE main() destroys the backend,
    // so the device is still alive for any teardown work). The device stays
    // alive regardless: the CAMetalLayer and WindowCocoa each hold their own
    // references to it.
    [(__bridge id)m_device release];
    m_device = nullptr;
    [(__bridge id)m_view release];
    m_view = nullptr;

    m_inited = false;
}

void SkiaMetalOverlay::resize(uint32_t w, uint32_t h) {
    // The renderer's resize() role (the size gate the base Renderer used to
    // run around platformResize): only act when the size actually changed.
    if (w == m_lastW && h == m_lastH) return;

    // The layer's drawable size (device pixels); the Skia surface is
    // recreated at the new size in prepareView (it is per-frame anyway).
    // Keep contentsScale in sync with the window (the reference's resize
    // does both): the drawable size is bounds * contentsScale.
    CAMetalLayer* layer = (__bridge CAMetalLayer*)m_layer;
    if (layer != nullptr) {
        if (m_window != nullptr)
            layer.contentsScale = [(__bridge NSWindow*)m_window backingScaleFactor];
        layer.drawableSize = CGSizeMake((CGFloat)w, (CGFloat)h);
    }
    m_lastW = w;
    m_lastH = h;
}

void SkiaMetalOverlay::prepareView() {
    // The Metal surface is per-frame: acquire the next drawable
    // (triple-buffered) and wrap its texture as the render surface. When no
    // drawable is available the frame is skipped — m_surface stays null and
    // the caller renders nothing, the last presented frame stays on screen.
    if (!m_syncResizeFrame && g_fsPhase.load() != 0) {
        // A full-screen transition is in flight: freeze the FREE-RUNNING
        // presentation — no nextDrawable (the pool would starve) and no draw
        // into the previous frame's texture (it is still in flight). The
        // pump-driven synchronous repaints (m_syncResizeFrame — WindowCocoa's
        // pumpFrame tracks the animating size and repaints every pump) render
        // through the animation instead, in BOTH directions (WindowCocoa.mm's
        // block comment (d)). The layer's permanent kCAGravityResizeAspect
        // only letterboxes a frame the pump could not render (e.g. a starved
        // drawable during the space switch).
        m_surface.reset();
        return;
    }
    CAMetalLayer* layer = (__bridge CAMetalLayer*)m_layer;
    if (layer == nil) return;  // not inited (or shut down)
    m_surface.reset();
    id<CAMetalDrawable> drawable = [layer nextDrawable];
    if (drawable == nil) return;
    // Diagnostic ([tetris][fs]): log when the swap-chain (drawable) size
    // changes, to correlate the Metal resize with the window/transition
    // events in WindowCocoa.mm's log.
    {
        static CGSize s_lastDrawSize = CGSizeZero;
        const CGSize ds = CGSizeMake(drawable.texture.width,
                                     drawable.texture.height);
        if (ds.width != s_lastDrawSize.width || ds.height != s_lastDrawSize.height) {
            s_lastDrawSize = ds;
            fprintf(stderr, "[tetris][fs] drawable size %lux%lu t=%.4f\n",
                    (unsigned long)ds.width, (unsigned long)ds.height,
                    CACurrentMediaTime());
        }
    }
    m_drawable = (void*)drawable;
    // Keep this frame's drawable alive for a same-frame screenshot readback:
    // presentFrame hands m_drawable to the present path (and nils it), but
    // the screenshot runs after the present, so it needs its own reference
    // to the texture. Refresh (release the previous frame's, keep the new
    // one).
    [(__bridge id)m_shotDrawable release];
    m_shotDrawable = (void*)[drawable retain];
    GrMtlTextureInfo info;
    info.fTexture.retain((__bridge GrMTLHandle)drawable.texture);
    const GrBackendRenderTarget rt =
            GrBackendRenderTargets::MakeMtl((int)m_lastW, (int)m_lastH, info);
    // kBGRA_8888, not kN32: both are BGRA8888 in memory, but in this Skia
    // they are distinct color types and the Metal caps table for
    // MTLPixelFormatBGRA8Unorm only lists kBGRA_8888 (and kBGR_888x) as
    // compatible — kN32 (kRGBA_8888) fails the wrap's format validation
    // (the same choice as Skia's tools/window/MetalWindowContext).
    m_surface = SkSurfaces::WrapBackendRenderTarget(
            m_gr.get(), rt, kTopLeft_GrSurfaceOrigin,
            kBGRA_8888_SkColorType, SkColorSpace::MakeSRGB(), nullptr);
    if (!m_surface) {
        // Once is enough: in a persistent failure (e.g. an abandoned GPU
        // context) this repeats every frame.
        static bool s_wrapFailedLogged = false;
        if (!s_wrapFailedLogged) {
            s_wrapFailedLogged = true;
            fprintf(stderr, "[tetris] WrapBackendRenderTarget null "
                    "(lastW=%u lastH=%u, texture size=%lux%lu, abandoned=%d)\n",
                    m_lastW, m_lastH,
                    (unsigned long)drawable.texture.width,
                    (unsigned long)drawable.texture.height,
                    m_gr ? (int)m_gr->abandoned() : -1);
        }
        return;
    }

    // Orientation (the same contract as the window platforms'
    // DisplayContentsHandlerForSkia::drawIntoBuffer flip — the macOS
    // threaded mode never reaches that callback, it is dead code here): the
    // game renderer maps its y-up world into this y-down surface without
    // compensation, so the raw scene arrives vertically mirrored. The Metal
    // chain presents the drawable as-is (logical = screen — the kTopLeft
    // wrap has no chain flip), so undo the mirror here. The surface is
    // re-wrapped every frame (its canvas starts with an identity CTM); the
    // caller's save/restore pairs stay balanced inside this base transform.
    SkCanvas* canvas = m_surface->getCanvas();
    canvas->translate(0, m_surface->height());
    canvas->scale(1, -1);
}

void SkiaMetalOverlay::presentFrame() {
    // The caller has just flushed — on Metal the flush commits the
    // draw command buffer on m_queue. The present goes on the NEXT
    // command buffer on the serial queue, via presentDrawable:: it runs
    // when that buffer is SCHEDULED (after the draws have executed) with
    // the submitting thread lock-stepped with WindowServer — the same
    // pattern as Skia's tools/window MetalWindowContext (known-good on this
    // OS/GPU). Presenting later from a completion handler instead (on a
    // Metal-internal thread, after the buffer already finished) gets the
    // frame SKIPPED by the display: the drawable is drawn into, the present
    // "succeeds", yet presentedTime stays 0 and the window stays dark.
    if (m_syncResizeFrame) {
        // Synchronous resize: the UI thread is blocked in
        // repaintSynchronous, still inside the resize CATransaction — and
        // this frame must be presented THERE (uiPresentFrame, with
        // presentsWithTransaction), so the new-size drawable commits with
        // the window's new bounds in the same transaction (same refresh).
        // A game-thread present would instead land on its own refresh —
        // one frame AFTER the bounds change: the one-frame "old content at
        // the new size" flicker on zoom/restore. Hand the drawable over and
        // signal the UI thread; syncPresent waits for its present.
        if (m_drawable == nullptr) {
            // No drawable (swap-queue backlog / a failed surface wrap):
            // nothing to present — complete the handshake so neither thread
            // blocks.
            std::lock_guard<std::mutex> lk(m_syncMutex);
            m_syncDone = true;
        } else {
            id<CAMetalDrawable> d = [(__bridge id<CAMetalDrawable>)m_drawable retain];
            m_syncDrawable = (void*)d;   // hand the +1 (taken above) over to the stash
            m_drawable = nullptr;        // drop the original (the nextDrawable borrow)
            std::lock_guard<std::mutex> lk(m_syncMutex);
            m_syncReady = true;
        }
        m_syncCv.notify_all();
        return;
    }
    if (m_drawable == nullptr) return;
    // MRC: the command buffer holds its own reference to the drawable while
    // pending — Skia's reference releases its ref right after commit — so
    // handing the drawable off and releasing ours here is safe.
    id<CAMetalDrawable> d = [(__bridge id<CAMetalDrawable>)m_drawable retain];
    m_drawable = nullptr;
    id<MTLCommandBuffer> cb = [(__bridge id<MTLCommandQueue>)m_queue commandBuffer];
    if (cb == nil) {
        [d release];
        return;
    }
    [cb presentDrawable:d];
    [cb commit];
    [d release];
}

void SkiaMetalOverlay::uiPresentFrame() {
    // UI (main) thread, called from repaintSynchronous INSIDE the resize
    // CATransaction (windowDidResize:) — and from the main loop's pump: after
    // a full-screen transition (fsFinishTransition no longer repaints itself
    // — see WindowCocoa.mm: the main thread must not block while a transition
    // is closing) AND through the whole ENTER/EXIT animations (the pump
    // tracks the animating size, so every pump repaints the window's current
    // size — WindowCocoa.mm's block comment (d)). Wait for the game thread
    // to have flushed this frame (and stashed its drawable), then present
    // the drawable FROM HERE.
    if (!m_inited) {
        // The game thread has not built the Metal stack yet (a resize racing
        // the startup — the overlay is created by the contents handler before
        // WindowCocoa's init runs): complete the handshake WITHOUT presenting
        // (the frame is dropped; the layer keeps its last presented one) so
        // the UI thread's repaintSynchronous does not block 2 s per pump.
        std::lock_guard<std::mutex> lk(m_syncMutex);
        m_syncReady = false;
        m_syncDone = true;
        m_syncCv.notify_all();
        return;
    }
    // Every wait here is bounded (2 s) and the timeout releases the game
    // thread (m_syncDone) — a stall drops a frame, it never wedges a thread.
    // For a NORMAL resize the present is tied to THIS transaction
    // (presentsWithTransaction, see the flag set below): it goes to the
    // screen with the same commit that carries the window's new bounds — the
    // new-size content and the frame change land in the same refresh
    // (CAMetalLayer: "When true, changes to the MTL content are sent to the
    // screen via the standard CATransaction mechanisms"; with the default NO
    // they appear "asynchronously to normal layer updates" — the flicker we
    // are fixing). The transition-end present is NOT tied (the space switch
    // would hold the transaction).
    //
    // Deliberately NO waitUntilScheduled around the present (the generic
    // recipe for this has one): with a transaction-tied present the buffer
    // is only "scheduled" when THIS transaction commits, and that happens
    // only after the resize handler returns — waiting for it in here would
    // deadlock. The commit is enough: on the serial queue the present runs
    // after the draw command buffer, and the transaction commit is the sync
    // point.
    //
    // The presentsWithTransaction window is microseconds (set, commit,
    // unset) on the MAIN thread — the thread that created and installed
    // this layer; the present itself stays a plain [cb presentDrawable:] +
    // commit on the serial queue, exactly like the normal path.
    id<CAMetalDrawable> d = nil;
    {
        std::unique_lock<std::mutex> lk(m_syncMutex);
        // Far beyond a synchronous frame; a timeout means the game thread
        // stalled (a resize racing the quit, or a nextDrawable that is
        // waiting out the space switch) — bail without presenting.
        if (!m_syncCv.wait_for(lk, std::chrono::seconds(2),
                               [this] { return m_syncReady || m_syncDone; })) {
            static bool s_timeoutLogged = false;
            if (!s_timeoutLogged) {
                s_timeoutLogged = true;
                fprintf(stderr, "[tetris] uiPresentFrame: game loop did not "
                                "flush the resize frame within 2 s (timeout)\n");
            }
            // Fail-safe: the game thread's syncPresent waits for
            // m_syncDone, and we will never present this frame — without
            // this signal it would wait FOREVER here, and the next
            // repaintSynchronous would then wedge the UI thread in its
            // bookkeeping wait (the stuck two-space state). Setting it drops
            // this frame (the layer keeps its last presented one) and lets
            // the game thread proceed.
            m_syncDone = true;
            m_syncCv.notify_all();
            return;
        }
        if (m_syncReady) {
            // Take the stashed drawable. The game thread cannot drop
            // m_syncDrawable before m_syncDone (it waits for it), so the
            // retain is safe.
            m_syncReady = false;
            d = [(__bridge id<CAMetalDrawable>)m_syncDrawable retain];
        }
    }
    if (d == nil) return;  // no drawable this frame; the handshake is done
    fprintf(stderr, "[tetris][fs] uiPresentFrame %lux%lu t=%.4f\n",
            (unsigned long)d.texture.width, (unsigned long)d.texture.height,
            CACurrentMediaTime());
    CAMetalLayer* layer = (__bridge CAMetalLayer*)m_layer;
    // Tie this present to the caller's CATransaction for a NORMAL resize
    // (g_fsPhase == 0): that is the "new-size content and new bounds in the
    // same refresh" flicker fix. The windowDidResize path (normal resize) and
    // the main loop's pump after a transition (fsFinishTransition no longer
    // repaints itself) both run with g_fsPhase == 0, so their present is tied
    // to the pump's / resize's implicit transaction. Even if the space switch
    // is still holding that transaction, the main thread does NOT block:
    // commit() returns immediately and the drawable simply waits in the queue
    // for the transaction's commit, so the frame lands with the switch — no
    // stall (fix-macos-fullscreen-exit-hang.md, cause 3). The pump-driven
    // presents of the ENTER/EXIT animations run with g_fsPhase != 0 and are
    // left UNTIED (the check below): the transaction would be held by the
    // space switch for ~500 ms, and the animation needs every frame to land
    // on its own refresh instead (WindowCocoa.mm's block comment (d)).
    layer.presentsWithTransaction = (g_fsPhase.load() == 0);
    id<MTLCommandBuffer> cb = [(__bridge id<MTLCommandQueue>)m_queue commandBuffer];
    if (cb != nil) {
        [cb presentDrawable:d];
        [cb commit];
    }
    // Restore the AMBIENT value: NO. WindowCocoa.mm owns the flag for the
    // whole transition (fsBeginTransition); this only undoes the one-present
    // tie above.
    layer.presentsWithTransaction = NO;
    {
        std::lock_guard<std::mutex> lk(m_syncMutex);
        m_syncDone = true;
    }
    m_syncCv.notify_all();
    [d release];
}

void SkiaMetalOverlay::syncPresent() {
    if (m_syncResizeFrame) {
        // The UI thread presents this frame inside the resize transaction
        // (uiPresentFrame): wait for its present to be committed, then drop
        // the stashed drawable (the present command buffer holds its own
        // reference while it is pending).
        {
            std::unique_lock<std::mutex> lk(m_syncMutex);
            // BOUNDED: a block here forever would wedge this (game) thread,
            // and the next repaintSynchronous would then wedge the UI thread
            // behind it — the stuck two-space state. The UI side signals
            // m_syncDone even when it gives up (its own 2 s timeout), so a
            // timeout here means the UI thread is gone for good (a quit);
            // drop the frame and reset the handshake (the layer keeps its
            // last presented frame).
            if (!m_syncCv.wait_for(lk, std::chrono::seconds(3),
                                   [this] { return m_syncDone; })) {
                static bool s_timeoutLogged = false;
                if (!s_timeoutLogged) {
                    s_timeoutLogged = true;
                    fprintf(stderr, "[tetris] platformSyncPresent: UI present "
                                    "did not arrive within 3 s (timeout)\n");
                }
                m_syncReady = false;
            }
            m_syncDone = false;
            // Drop the stashed pointer (under the lock: the UI's grab of it
            // in uiPresentFrame is under this same lock). MRC: this is a
            // bare drop — the +1 the stash carried lives until process exit
            // (mirroring libgamewindow); the UI thread's retain keeps the
            // drawable alive while it presents, and the layer recycles it
            // after.
            m_syncDrawable = nullptr;
        }
        return;
    }
    // The UI thread is blocked here (windowDidResize's synchronous
    // repaint): wait for all previously submitted command buffers (the
    // draws AND the present) to complete — commit an empty command buffer
    // and wait for IT: on the serial queue it finishes after everything
    // committed before it (the Metal 4 queue class has no
    // waitUntilCompleted: of its own). Since the present rides on its
    // command buffer (presentDrawable:), it is guaranteed serviced by the
    // time this wait returns.
    if (m_queue == nullptr) return;
    id<MTLCommandBuffer> cb = [(__bridge id<MTLCommandQueue>)m_queue commandBuffer];
    if (cb == nil) return;
    [cb commit];
    [cb waitUntilCompleted];
}

bool SkiaMetalOverlay::readFramePixels(uint32_t* w, uint32_t* h,
                                       std::vector<uint8_t>* pixels) {
    // Read the current frame's drawable texture back into a shared buffer
    // (the renderer's platformRequestScreenShot role, MINUS the BMP write —
    // the caller owns the file; see the frontend's Renderer::
    // requestScreenShot). The blit runs after the draws AND the present
    // (the caller flushes — flushAndSubmit — and the present command buffer
    // is on the serial queue before this one), so it reads the completed,
    // presented frame. waitUntilCompleted (a command buffer method,
    // available on Metal 4 / macOS 26) makes it synchronous.
    if (m_shotDrawable == nullptr) {
        fprintf(stderr, "[tetris] screenshot: no drawable\n");
        return false;
    }
    id<MTLTexture> tex = [(__bridge id<CAMetalDrawable>)m_shotDrawable texture];
    if (tex == nil) {
        fprintf(stderr, "[tetris] screenshot: drawable has no texture\n");
        return false;
    }
    uint32_t rw = (uint32_t)tex.width;
    uint32_t rh = (uint32_t)tex.height;
    size_t rowBytes = (size_t)rw * 4;   // MTLPixelFormatBGRA8Unorm: 4 bytes/px
    size_t bytes = rowBytes * rh;
    id<MTLBuffer> buf =
            [(__bridge id<MTLDevice>)m_device
                    newBufferWithLength:bytes options:MTLResourceStorageModeShared];
    if (buf == nil) {
        fprintf(stderr, "[tetris] screenshot: readback buffer alloc failed\n");
        return false;
    }
    id<MTLCommandBuffer> cb = [(__bridge id<MTLCommandQueue>)m_queue commandBuffer];
    if (cb == nil) {
        [buf release];
        fprintf(stderr, "[tetris] screenshot: command buffer creation failed\n");
        return false;
    }
    id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
    [blit copyFromTexture:tex
              sourceSlice:0
              sourceLevel:0
             sourceOrigin:MTLOriginMake(0, 0, 0)
               sourceSize:MTLSizeMake(rw, rh, 1)
                 toBuffer:buf
        destinationOffset:0
   destinationBytesPerRow:rowBytes
   destinationBytesPerImage:bytes];
    [blit synchronizeResource:buf];   // macOS: sync GPU data back to the CPU
    [blit endEncoding];
    [cb commit];
    [cb waitUntilCompleted];
    if ([cb status] == MTLCommandBufferStatusError) {
        fprintf(stderr, "[tetris] screenshot: readback failed: %s\n",
                [[cb error] description].UTF8String);
        [buf release];
        return false;
    }
    pixels->assign(bytes, 0);
    memcpy(pixels->data(), buf.contents, bytes);
    [buf release];
    // The drawable texture is B,G,R,A bytes and the scene is opaque (alpha
    // 255 everywhere): the caller writes the 24-bit BGR BMP straight from
    // it (writeBmp, isBgra=true, yflip=false).
    if (w != nullptr) *w = rw;
    if (h != nullptr) *h = rh;
    return true;
}

}  // namespace purist::graphics::skia
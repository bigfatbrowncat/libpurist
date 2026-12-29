// Cocoa implementation of the WindowCocoa display backend (macOS).
//
// A port of libgamewindow's cocoa window layer (platform/cocoa/window.mm):
// the custom full-screen transition, the two transition watchdogs, the
// constrainFrameRect bypass, the synchronous-resize handshake, the ResizeAspect
// contents gravity, the held-key dedup / focus-loss flush and the
// TETRIS_FS_TEST hook are preserved verbatim. The
// differences are structural only:
//   - the C API (ui/window.h) becomes the libpurist DisplayBackend
//     (WindowCocoa::Impl + the s_self pattern, like WindowWin32);
//   - the key queue (s_keys + uiPopKey) becomes the KeyboardHandler forwarding
//     (layoutCode = the xkb keysym the kVK_* code translates to — KVKKeysymTable.h,
//     the unified key-delivery code space every backend delivers; rawCode = the
//     kVK_* hardware code; the frontend maps the keysyms — TetrisKeyboard in
//     main.cpp);
//   - the frame-sync callback (uiSetFrameSyncCallback) becomes the contents
//     handler's onFrameSync hook (DisplayContentsHandler), called
//     SYNCHRONOUSLY inside windowDidResize (the new-size frame is presented
//     from there, inside the resize CATransaction — see SkiaMetalOverlay's
//     uiPresentFrame);
//   - uiPumpEvents becomes processFd -> Impl::pumpFrame (the NSApp pump + the
//     transition watchdogs + the per-pump synchronous repaint — the
//     libgamewindow main loop's repaintSynchronous role, which lives here:
//     the main loop body IS the event loop iteration).
//
// Threading: this backend lives on the MAIN thread. The game runs on a
// dedicated game thread (libpurist's threaded mode): it owns the renderer and
// every Metal submit (the SkiaMetalOverlay). This backend only pumps events,
// drives the synchronous-resize handshake and runs the full-screen transition
// watchdogs. The CAMetalLayer is created and installed HERE, on the main
// thread, before the window is shown (see the metaltest3 bisection note in
// Impl::init).
//
// MRC: no -fobjc-arc anywhere in the tree — the +1/+0 balance of every
// alloc/copy property is managed explicitly (see Impl::shutdown).

#import "WindowCocoa.h"

#import <Cocoa/Cocoa.h>
#import <Metal/Metal.h>
#import <QuartzCore/QuartzCore.h>
#import <QuartzCore/CAMetalLayer.h>
#import <QuartzCore/CAConstraintLayoutManager.h>

#include <purist/graphics/DisplayContentsHandler.h>
#include <purist/graphics/VisualProvider.h>
#include <purist/input/KeyboardHandler.h>

#include "KVKKeysymTable.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

// The full-screen transition phase (0 none, 1 entering, 2 exiting; main
// thread). DEFINED HERE at global scope: the SkiaMetalOverlay
// (libpurist_graphics_skia) extern-declares it for its freeze gate — both
// libraries are always linked together in a macOS Metal build.
std::atomic<int> g_fsPhase{0};

namespace purist::graphics {

// The frame budget (ms): the same 16 ms libgamewindow's uiPumpEvents(0.016)
// paced the loop with. The NSApp pump inside processFd blocks at most this
// long (nextEventMatchingMask: until the deadline), so the event loop's
// iteration cadence is ~60 Hz even with no events in flight.
static constexpr int kFrameBudgetMs = 16;

// ---------------------------------------------------------------------------
//  WindowCocoa::Impl — the backend's state. Single window, single (main)
//  thread: every member is touched from the main thread only (the key
//  forwarding is synchronous — no queue, no mutex; the pixel size is atomic
//  because the game thread reads it through the resize handshake).
// ---------------------------------------------------------------------------
struct WindowCocoa::Impl {
    // The display contents handler (title / setNativeGraphicsContext /
    // onFrameSync). Never null (the factory requires it).
    std::shared_ptr<DisplayContentsHandler> contents;
    // The input handler the window's key events are forwarded to (optional).
    std::shared_ptr<purist::input::KeyboardHandler> keyboardHandler;
    // The stateless platform-neutral Keyboard the backend forwards its key
    // events through (libpurist's KeyboardHandler callbacks take a Keyboard&;
    // same as WindowWin32's).
    purist::input::Keyboard keyboard;
    // Key codes currently held down (main thread only — no lock needed): the
    // system's key auto-repeat re-fires keyDown: while a key is down, but only
    // the first press is a fresh press (repeat == false); the game implements
    // its own key repeater.
    std::set<unsigned short> heldKeys;
    // The single display this backend offers (mode = the initial window size,
    // in POINTS).
    std::shared_ptr<CocoaDisplay> display;
    // The window size in POINTS (TETRIS_WINDOW_SIZE; default 640x640). The
    // CAMetalLayer scales the drawable by the window's backingScaleFactor.
    uint32_t winW = 640;
    uint32_t winH = 640;

    Impl(std::shared_ptr<DisplayContentsHandler> contents,
         std::shared_ptr<purist::input::KeyboardHandler> keyboardHandler)
        : contents(std::move(contents)), keyboardHandler(std::move(keyboardHandler)) {}
    ~Impl() = default;

    // NSApp + menu + finishLaunching, the env hooks (TETRIS_WINDOW_SIZE /
    // TETRIS_FS_TEST), the window + the CAMetalLayer
    // (created and installed HERE, on the main thread, BEFORE the window is
    // shown) and the setNativeGraphicsContext hook. Throws when the Metal
    // device or the window cannot be set up (Impl::shutdown tears the partial
    // setup down).
    void init();
    // Tear the window / delegate down (MRC release) and clear s_self.
    void shutdown();
    // One event-loop iteration: the transition watchdogs, the animating-size
    // tracker, the test hooks, the NSApp pump (blocking at most the frame
    // budget) and the per-pump synchronous repaint (contents->onFrameSync —
    // the libgamewindow main loop's repaintSynchronous role).
    void pumpFrame();

    // Key delivery (TetrisView's keyDown:/keyUp: reach the Impl through
    // s_self): the layoutCode is the xkb keysym the kVK_* code translates to
    // (KVKKeysymTable.h — the unified key-delivery code space), the rawCode
    // the kVK_* hardware code (the frontend maps the keysyms — TetrisKeyboard
    // in main.cpp); the modifiers come from the event's flag mask; the LED
    // state is not tracked.
    void onKeyDown(NSEvent* event);
    void onKeyUp(NSEvent* event);
    // The window stopped being key (focus lost to another app / a Space
    // switch): the key-ups of still-held keys are NOT guaranteed to arrive —
    // flush them so the game's "held" state cannot go stale.
    void flushHeldKeys();
};

// ---------------------------------------------------------------------------
//  File-scope state (single window, single main thread — the same shape as
//  libgamewindow's window.mm; the ObjC classes below reach it directly).
// ---------------------------------------------------------------------------
static NSApplication* s_app = nil;
static NSWindow* s_window = nil;
static id s_delegate = nil;
static WindowCocoa::Impl* s_self = nullptr;
static std::atomic<bool> s_quit{false};
// The content size in DEVICE pixels (bounds * backingScaleFactor), updated by
// updatePixelSize() — the size the synchronous-resize handshake presents.
static std::atomic<uint32_t> s_pxW{0};
static std::atomic<uint32_t> s_pxH{0};

// Test hook: TETRIS_FS_TEST="t1 t2 ..." (seconds after launch) toggles the
// window's full-screen state at each time — the programmatic twin of the
// green button (NSWindow's toggleFullScreen: drives the same custom
// transition: windowWillEnter/Exit + customWindowsTo* + startCustomAnimation
// *). Lets the transition be exercised headlessly with fs.log.
static double s_fsTestT[8];
static int s_fsTestCount = 0;
static int s_fsTestStep = 0;
static double s_fsTestT0 = -1.0;

static void updatePixelSize() {
    if (s_window == nil) return;
    NSView* cv = [s_window contentView];
    CGFloat scale = [s_window backingScaleFactor];
    NSRect b = [cv bounds];
    s_pxW = (uint32_t)(b.size.width * scale + 0.5f);
    s_pxH = (uint32_t)(b.size.height * scale + 0.5f);
}

// --- Full-screen transition (the green button) ------------------------------
// AppKit's DEFAULT transition animates a static snapshot of the window, which
// mismatches the live Metal drawable. So the transition is CUSTOM
// (NSWindowDelegate's customWindowsTo(Enter|Exit)FullScreenForWindow: +
// window:startCustomAnimationTo(Enter|Exit)FullScreenWithDuration:): AppKit
// still performs the state/space switch, but WE animate the visual.
//
// (a) THE LIVE WINDOW IS THE TRANSITION WINDOW, AND IT STAYS ON SCREEN.
//     customWindowsTo* returns the live window itself and never orders it
//     out. When the passed duration elapses, AppKit moves the windows it was
//     given into the destination space. A window that is ordered out at that
//     moment, or a stand-in returned in its place, is NOT carried along:
//     the stand-in lands on the full-screen space (headless, menu bar still
//     visible: it is not a full-screen window) and the real window stays on
//     the desktop (titled, black: the render loop is frozen). That was the
//     "split across two Spaces" of the earlier snapshot-window design.
//
// (b) THE STYLE MASK IS THE WINDOW'S FULL-SCREEN STATE. AppKit's own
//     transition switches it; a custom one must do it itself:
//     startCustomAnimationToEnter SETS NSWindowStyleMaskFullScreen before
//     animating, startCustomAnimationToExit CLEARS it before animating.
//
// (c) TIMING. AppKit starts the space switch when the duration it passed
//     elapses, whatever our animation is doing — so the animation deliberately
//     LANDS EARLY AND PARKS: it runs for kFsLandAtFraction of the requested
//     duration (strong ease-out onto the exact target), then holds. The
//     space-switch stall that follows then freezes an already-full-screen
//     (enter) / already-restored (exit) window instead of a window mid-zoom.
//     The transition FINISHES at windowDidEnter/DidExitFullScreen:
//     (the space switch), not in the animation's completion: the two race at
//     ~duration. constrainFrameRect:toScreen: is bypassed while a transition
//     is in flight (TetrisWindow), so the enter animation lands exactly on the
//     full screen frame instead of 32 pt short under the menu bar.
//
// (d) PRESENTATION. The content TRACKS the window in BOTH directions:
//     pumpFrame polls the animating content size into s_pxW/s_pxH while
//     g_fsPhase != 0, and the per-pump onFrameSync (pumpFrame) renders the
//     scene at the size the window has RIGHT NOW (the frontend's
//     repaintSynchronous handshake). The synchronous repaint path is NOT
//     gated by g_fsPhase (the freeze gate in SkiaMetalOverlay::prepareView
//     covers only the free-running frames), so the enter AND the exit render
//     through the whole animation. Every rendered frame then has the aspect
//     of the bounds it fills (ResizeAspect fits it 1:1, no bars), the
//     picture's aspect changes GRADUALLY with the window (windowed <-> full
//     screen), and the last animation frame is already the final one — no
//     rescale jump when the space switch lands (the old behavior: the frozen
//     pre-transition frame, letterboxed, was swapped for the first
//     post-transition render only AFTER the switch — a visible scale jump).
//     Every present is UNTIED from the CATransaction for the whole transition
//     (fsBeginTransition: presentsWithTransaction = NO,
//     allowsNextDrawableTimeout = YES), because the WindowServer holds
//     transactions for ~500 ms during the space switch; the latter arms the
//     1 s timeout so nextDrawable returns nil instead of blocking indefinitely
//     if the pool starves during the switch (that frame is skipped, the layer
//     keeps its last one, and the next pump re-signals the latest size).
//     The windowDidResize: synchronous repaint stays suppressed in BOTH
//     phases: the pump drives the repaints instead (the same handshake, the
//     same cadence as a drag resize).
//
// (e) EXIT TARGET. The saved windowed FRAME (fsExitFrameTarget): translated
//     onto the current screen if the display changed, clamped to its visible
//     area. The window is titled again when it lands (the mask was cleared at
//     the exit animation's start), so the round trip restores the exact
//     pre-click frame.
// (g_fsPhase itself is defined above, at global scope — the SkiaMetalOverlay
// extern-declares it.)
static NSRect s_savedFrame = NSZeroRect;   // windowed frame at the click
static NSRect s_enterTarget = NSZeroRect;  // the screen frame for the enter animation
// Watchdogs (checked by pumpFrame). If the space switch never arrives within
// duration + 1.5 s of startCustomAnimation*, or AppKit goes quiet for 4 s
// after the transition began, the transition is aborted and the window is
// restored to a usable state. Otherwise g_fsPhase would stay nonzero and the
// game thread's freeze gate would drop every frame.
static double s_fsAnimStartT = -1.0;
static double s_fsAnimDuration = 0.0;
static double s_fsBeginT = -1.0;
// The animation LANDS the frame at this fraction of AppKit's requested duration
// (strong ease-out onto the exact target), then PARKS: the space switch fires at
// the full requested duration regardless of our animation, so the stall that
// follows freezes an already-full-screen (enter) / already-restored (exit) window
// instead of a window mid-zoom — the visible "freeze + jump" at the end of the zoom.
static const NSTimeInterval kFsLandAtFraction = 0.48;

static void fsLog(const char* what);  // defined below

static CAMetalLayer* fsLayer() {
    return s_window ? (CAMetalLayer*)[[s_window contentView] layer] : nil;
}
// Enter/exit in flight: untie every present from the CATransaction (block
// comment (d)). Idempotent: windowWill(Enter|Exit)FullScreen: and
// customWindowsTo(Enter|Exit)FullScreenForWindow: both call it.
static void fsBeginTransition(int phase) {
    g_fsPhase = phase;
    s_fsAnimStartT = -1.0;              // no animation running yet (watchdog disarmed)
    s_fsBeginT = CACurrentMediaTime();  // arm the "AppKit went quiet" guard
    CAMetalLayer* l = fsLayer();
    if (l) {
        l.presentsWithTransaction = NO;
        // YES = the 1 s timeout is ARMED: nextDrawable returns nil (frame
        // skipped) when the pool starves instead of blocking forever. NO — the
        // previous value here — makes nextDrawable block INDEFINITELY until the
        // WindowServer hands a drawable back, which wedged the GAME thread for
        // the whole ~350 ms space switch (measured: a 386 ms + a 95 ms stall between
        // presents), stalling every animation frame that tried to present during
        // the switch. With YES the wait is bounded and the pump re-signals the
        // latest size ~16 ms later, so content resumes as soon as the pool refills.
        l.allowsNextDrawableTimeout = YES;
    }
}
// Back to the normal state. Deliberately does NOT repaint: the synchronous
// repaint is a blocking main<->game handshake, and the next pump's onFrameSync
// repaints the final size ~16 ms later anyway. Idempotent.
static void fsFinishTransition(void) {
    if (g_fsPhase == 0) return;
    fsLog("transition finished");
    updatePixelSize();
    g_fsPhase = 0;
    s_fsAnimStartT = -1.0;  // disarm the watchdogs
    s_fsBeginT = -1.0;
    CAMetalLayer* l = fsLayer();
    if (l) l.allowsNextDrawableTimeout = YES;
}
// The space switch happened (windowDidEnter/DidExitFullScreen:): the window
// is now in the space it belongs to. Idempotent.
static void fsSpaceSwitched(void) {
    if (g_fsPhase == 0) return;
    // makeKeyAndOrderFront round-trips to the WindowServer, which is still mid
    // space-switch here — the call can block ~100 ms and would stall this
    // did*FullScreen handler (and the pump that follows) right when the final
    // full-screen frame needs to go out. Defer it to the next run-loop turn: the
    // transition closes (g_fsPhase = 0) immediately, so the pump presents the
    // final-size frame without the extra wait. The live window was never
    // ordered out, so it is already visible in its new space — this is only a
    // key/visibility safety net, and s_window is re-checked when the block runs.
    dispatch_async(dispatch_get_main_queue(), ^{
        if (s_window != nil) [s_window makeKeyAndOrderFront:nil];
    });
    fsFinishTransition();
}
// The transition failed (windowDidFailTo*) or a watchdog fired: put the live
// window back where the user can see and use it.
static void fsAbortTransition(void) {
    if (g_fsPhase == 1) {
        // The enter failed: the window is still in the windowed space. Clear
        // the full-screen style (set at the animation's start) and restore
        // the frame.
        [s_window setStyleMask:[s_window styleMask] & ~NSWindowStyleMaskFullScreen];
        [s_window setFrame:s_savedFrame display:YES];
    } else if (g_fsPhase == 2) {
        // The exit failed: the window is still in the full-screen space.
        // Leave it a proper full-screen window; AppKit's fallback exit, which
        // follows didFailToExitFullScreen:, expects exactly that state.
        [s_window setStyleMask:[s_window styleMask] | NSWindowStyleMaskFullScreen];
        NSScreen* s = [s_window screen] ? [s_window screen] : [NSScreen mainScreen];
        [s_window setFrame:[s frame] display:YES];
    }
    [s_window makeKeyAndOrderFront:nil];
    // The transition size tracker (block comment (d)) may have left s_pxW/
    // s_pxH at an intermediate animation size: resync them with the restored
    // frame — from the next pump on, the game renders at whatever these say.
    updatePixelSize();
    g_fsPhase = 0;
    s_fsAnimStartT = -1.0;  // disarm the watchdogs
    s_fsBeginT = -1.0;
    CAMetalLayer* l = fsLayer();
    if (l) {
        l.presentsWithTransaction = NO;
        l.allowsNextDrawableTimeout = YES;
    }
}
// The exit's target (block comment (e)).
static NSRect fsExitFrameTarget(void) {
    NSRect frame = s_savedFrame;
    if (NSIsEmptyRect(frame))
        frame = s_window ? [s_window frame] : NSMakeRect(0, 0, 640, 640);
    NSScreen* current = (s_window && [s_window screen]) ? [s_window screen]
        : [NSScreen mainScreen];
    NSScreen* original = nil;
    for (NSScreen* s in [NSScreen screens])
        if (NSIntersectsRect([s frame], frame)) { original = s; break; }
    if (original != nil && original != current) {
        frame.origin.x += NSMinX([current frame]) - NSMinX([original frame]);
        frame.origin.y += NSMinY([current frame]) - NSMinY([original frame]);
    }
    NSRect visible = [current visibleFrame];
    frame.size.width  = MIN(frame.size.width,  visible.size.width);
    frame.size.height = MIN(frame.size.height, visible.size.height);
    frame.origin.x = MAX(NSMinX(visible),
                         MIN(frame.origin.x, NSMaxX(visible) - frame.size.width));
    frame.origin.y = MAX(NSMinY(visible),
                         MIN(frame.origin.y, NSMaxY(visible) - frame.size.height));
    return frame;
}

static void fsLog(const char* what) {
    NSRect f = s_window ? [s_window frame] : NSZeroRect;
    NSView* cv = s_window ? [s_window contentView] : nil;
    NSRect b = cv ? [cv bounds] : NSZeroRect;
    CAMetalLayer* l = cv ? (CAMetalLayer*)[cv layer] : nil;
    const int vis = s_window ? (int)[s_window isVisible] : -1;
    // The full-screen style bit: must be 1 from startCustomAnimationToEnter
    // until startCustomAnimationToExit.
    const int fsm = s_window
        ? (int)(((NSUInteger)[s_window styleMask] & NSWindowStyleMaskFullScreen) != 0) : -1;
    // Whether the window is on the active space (the split shows up as 0
    // after didEnterFullScreen).
    const int onSpace = s_window ? (int)[s_window isOnActiveSpace] : -1;
    NSString* g = l ? l.contentsGravity : nil;
    fprintf(stderr, "[tetris][fs] %s t=%.4f org=%.0f,%.0f frame=%gx%g content=%gx%g "
            "layer=%gx%g drawable=%lux%lu px=%ux%u gravity=%s vis=%d fs=%d space=%d\n",
            what, CACurrentMediaTime(),
            f.origin.x, f.origin.y, f.size.width, f.size.height, b.size.width, b.size.height,
            l ? l.bounds.size.width : 0.0, l ? l.bounds.size.height : 0.0,
            l ? (unsigned long)l.drawableSize.width : 0UL,
            l ? (unsigned long)l.drawableSize.height : 0UL,
            s_pxW.load(), s_pxH.load(),
            g ? g.UTF8String : "(nil)", vis, fsm, onSpace);
}

}  // namespace purist::graphics

// The ObjC view/window/delegate classes below must live at GLOBAL scope:
// clang rejects @interface/@implementation inside a C++ namespace
// ("Objective-C declarations may only appear in global scope"), and the
// original libgamewindow window.mm (which has no namespace) gave the classes
// the same unqualified reach into the file-scope state. The using-directive
// restores exactly that for the class methods (s_self, the fs* transition
// helpers, ...).
using namespace purist::graphics;

// ---------------------------------------------------------------------------
//  The content view: first responder + key delivery. The kVK_* hardware key
//  code is forwarded to the Impl as the rawCode; the layoutCode is the xkb
//  keysym it translates to (KVKKeysymTable.h — the unified key-delivery code
//  space every backend delivers; the frontend maps the keysyms —
//  TetrisKeyboard in main.cpp). The system's
//  auto-repeat re-fires keyDown: for a key that is already down: only the
//  first press is a fresh press (repeat == false); the game implements its own
//  key repeater.
// ---------------------------------------------------------------------------
@interface TetrisView : NSView
@end
@implementation TetrisView
    - (BOOL)acceptsFirstResponder { return YES; }
- (void)keyDown:(NSEvent*)event {
    WindowCocoa::Impl* impl = s_self;
    if (impl != nullptr) impl->onKeyDown(event);
}
- (void)keyUp:(NSEvent*)event {
    WindowCocoa::Impl* impl = s_self;
    if (impl != nullptr) impl->onKeyUp(event);
}
@end

// The window stopped being key (focus lost to another app / a Space switch):
// the key-ups of still-held keys are NOT guaranteed to arrive — flush them so
// the game's "held" state cannot go stale. Called from the delegate's
// windowDidResignKey: (NSView has no resignKey hook — the old -resignKey
// override here never fired).

// The window, with one override: the standard constrainFrameRect:toScreen:
// keeps a window's title bar reachable on screen, which would clamp the
// custom full-screen animation's target (the full screen frame, including the
// menu-bar area) to the visible area — the window would land 32 pt short,
// under the menu bar, and the space switch would have to finish the move.
// While a transition is in flight the constraint is bypassed so the animation
// lands exactly on the true full-screen frame (verified in fs.log; see the
// block comment).
@interface TetrisWindow : NSWindow
@end
@implementation TetrisWindow
    - (NSRect)constrainFrameRect:(NSRect)frameRect toScreen:(NSScreen*)screen {
    if (g_fsPhase != 0)
        return frameRect;
    return [super constrainFrameRect:frameRect toScreen:screen];
}
@end

@interface TetrisWinDelegate : NSObject
@end
@implementation TetrisWinDelegate
    - (BOOL)windowShouldClose:(NSWindow*)sender {
    (void)sender;
    s_quit = true; // block the raw close; the event loop stops (shouldQuit) and main() performs a clean shutdown
    return NO;
}
- (void)windowDidResignKey:(NSNotification*)note {
    (void)note;
    if (s_self != nullptr) s_self->flushHeldKeys();
}
- (void)windowWillEnterFullScreen:(NSNotification*)note {
    (void)note;
    fsBeginTransition(1);
    fsLog("willEnterFullScreen");
}
- (void)windowWillExitFullScreen:(NSNotification*)note {
    (void)note;
    fsBeginTransition(2);
    fsLog("willExitFullScreen");
}
// --- Custom transition (see the block comment above) ----------------------
- (NSArray*)customWindowsToEnterFullScreenForWindow:(NSWindow*)window {
    s_savedFrame = [window frame];
    NSScreen* screen = [window screen] ? [window screen] : [NSScreen mainScreen];
    s_enterTarget = [screen frame];
    fsBeginTransition(1);  // idempotent (windowWillEnterFullScreen: too)
    fsLog("customWindowsToEnterFullScreen");
    // The LIVE window, left on screen (block comment (a)).
    return [NSArray arrayWithObject:window];
}
- (NSArray*)customWindowsToExitFullScreenForWindow:(NSWindow*)window {
    fsBeginTransition(2);  // idempotent (windowWillExitFullScreen: too)
    fsLog("customWindowsToExitFullScreen");
    return [NSArray arrayWithObject:window];
}
- (void)window:(NSWindow*)window startCustomAnimationToEnterFullScreenWithDuration:(NSTimeInterval)duration {
    { char b[160]; snprintf(b, sizeof(b), "startCustomAnimationToEnterFullScreen dur=%.3f land=%.3f", duration, duration * kFsLandAtFraction); fsLog(b); }
    // REQUIRED (block comment (b)): full-screen style BEFORE animating.
    // AppKit ENFORCES the style by pre-sizing the window to the full-screen
    // frame — a visible ~30 ms blip at (0,0) (bottom-left, stale letterboxed
    // drawable) right before the zoom starts. Pre-empt it: position the window
    // at the enter target first (display:NO — the model frame moves, nothing
    // reaches the screen), so the enforcement finds the window already there
    // and skips the pre-size; then snap back to the windowed frame (also
    // uncommitted). The run loop commits the windowed frame only — the blip
    // is never composited.
    NSRect saved = [window frame];
    [window setFrame:s_enterTarget display:NO];
    [window setStyleMask:[window styleMask] | NSWindowStyleMaskFullScreen];
    [window setFrame:saved display:NO];
    { NSRect fr = [window frame]; char b[160]; snprintf(b, sizeof(b), "afterStyleMask org=%.0f,%.0f frame=%gx%g", fr.origin.x, fr.origin.y, fr.size.width, fr.size.height); fsLog(b); }
    s_fsAnimStartT = CACurrentMediaTime();  // arm the watchdog
    s_fsAnimDuration = duration;
    [NSAnimationContext runAnimationGroup:^(NSAnimationContext* ctx) {
        // Land early and park (kFsLandAtFraction): the space-switch stall that
        // follows freezes the already-full-screen window instead of a mid-zoom one.
        ctx.duration = duration * kFsLandAtFraction;
        ctx.timingFunction = [CAMediaTimingFunction
            functionWithControlPoints:0.15f :0.85f :0.30f :1.0f];  // strong ease-out
        [[s_window animator] setFrame:s_enterTarget display:YES];
    } completionHandler:^{
        // Finishing happens at the space switch (block comment (c)).
        fsLog("enter animation done");
    }];
}
- (void)window:(NSWindow*)window startCustomAnimationToExitFullScreenWithDuration:(NSTimeInterval)duration {
    const NSRect target = fsExitFrameTarget();
    { char b[160]; snprintf(b, sizeof(b), "startCustomAnimationToExitFullScreen dur=%.3f land=%.3f", duration, duration * kFsLandAtFraction); fsLog(b); }
    // REQUIRED (block comment (b)): leave the full-screen style BEFORE
    // animating, so the window is titled again when the switch moves it back.
    [window setStyleMask:[window styleMask] & ~NSWindowStyleMaskFullScreen];
    s_fsAnimStartT = CACurrentMediaTime();  // arm the watchdog
    s_fsAnimDuration = duration;
    [NSAnimationContext runAnimationGroup:^(NSAnimationContext* ctx) {
        // Land early and park (kFsLandAtFraction): the window is already at its
        // restored size when the space-switch stall hits and moves it back.
        ctx.duration = duration * kFsLandAtFraction;
        ctx.timingFunction = [CAMediaTimingFunction
            functionWithControlPoints:0.15f :0.85f :0.30f :1.0f];  // strong ease-out
        [[s_window animator] setFrame:target display:YES];
    } completionHandler:^{
        fsLog("exit animation done");
    }];
}
- (void)windowDidEnterFullScreen:(NSNotification*)note {
    (void)note;
    fsLog("didEnterFullScreen");
    fsSpaceSwitched();
}
- (void)windowDidExitFullScreen:(NSNotification*)note {
    (void)note;
    fsLog("didExitFullScreen");
    fsSpaceSwitched();
}
- (void)windowDidFailToEnterFullScreen:(NSWindow*)window {
    (void)window;
    fsLog("didFailToEnterFullScreen");
    fsAbortTransition();
}
- (void)windowDidFailToExitFullScreen:(NSWindow*)window {
    (void)window;
    fsLog("didFailToExitFullScreen");
    fsAbortTransition();
}
- (void)windowDidMove:(NSNotification*)note {
    (void)note;
    if (g_fsPhase != 0)
        fsLog("windowDidMove (transition)");
}
- (void)windowDidResize:(NSNotification*)note {
    (void)note;
    if (g_fsPhase != 0) {
        // A full-screen transition is in flight (block comment (d)): no
        // new-size present here. pumpFrame tracks the animating size into
        // s_pxW/s_pxH and its per-pump onFrameSync drives the repaints —
        // deliberately not from this notification.
        fsLog("windowDidResize (suppressed: full-screen transition)");
        return;
    }
    updatePixelSize();
    fsLog("windowDidResize");
    // Continuous resizing: repaint the new size synchronously, right inside
    // the resize notification. onFrameSync() presents the new-size frame from
    // here inside this resize CATransaction (presentsWithTransaction — see
    // SkiaMetalOverlay's uiPresentFrame), so the content and the window's new
    // bounds commit in the same refresh.
    if (s_self != nullptr && s_self->contents != nullptr)
        s_self->contents->onFrameSync(s_pxW.load(), s_pxH.load());
}
@end

namespace purist::graphics {

// ---------------------------------------------------------------------------
//  WindowCocoa::Impl — implementation
// ---------------------------------------------------------------------------
void WindowCocoa::Impl::init() {
    s_self = this;

    // TETRIS_WINDOW_SIZE="w h" (test hook, like TETRIS_SMOKE_TEST): the
    // window size in POINTS (the CAMetalLayer scales the drawable by the
    // window's backingScaleFactor); absent/bad -> 640x640. (The threaded
    // mode bypasses negotiateMode/chooseMode entirely — unlike WindowWin32,
    // the backend reads the size itself.)
    uint32_t w = 640, h = 640;
    if (const char* e = ::getenv("TETRIS_WINDOW_SIZE")) {
        if (sscanf(e, "%u %u", &w, &h) == 2 && w >= 32 && h >= 32) {
            fprintf(stderr, "[tetris] window size override: %ux%u\n", w, h);
        } else {
            fprintf(stderr, "[tetris] bad TETRIS_WINDOW_SIZE '%s' (want 'w h'); using 640x640\n", e);
            w = h = 640;
        }
    }
    winW = w;
    winH = h;

    // --- NSApp + menu + launch finish (libgamewindow's uiInit verbatim) -----
    s_app = [NSApplication sharedApplication];
    [s_app setActivationPolicy:NSApplicationActivationPolicyRegular];

    NSMenu* mainMenu = [[NSMenu alloc] init];
    NSMenuItem* appItem = [[NSMenuItem alloc] init];
    [mainMenu addItem:appItem];
    NSMenu* appMenu = [[NSMenu alloc] initWithTitle:@"Tetris"];
    [appMenu addItemWithTitle:@"Quit Tetris" action:@selector(terminate:) keyEquivalent:@"q"];
    [appItem setSubmenu:appMenu];
    [s_app setMainMenu:mainMenu];

    // We pump events manually (nextEventMatchingMask, see pumpFrame)
    // instead of [NSApp run] — so finish the launch explicitly, exactly what
    // [NSApp run] does first (the app must be fully launched before it starts
    // processing events).
    //
    // [NSApp run] itself is NOT usable here: the sk_app pattern (a delegate
    // calling [NSApp stop:nil] in applicationDidFinishLaunching:) does not
    // reliably return on this OS/session — verified with diag/runprobe: the
    // notification fires, stop: is called, yet [NSApp run] never returns. A
    // hang here would leave the game without a window and without a way to
    // quit.
    [s_app finishLaunching];

    if (const char* e = ::getenv("TETRIS_FS_TEST")) {
        const char* p = e;
        while (s_fsTestCount < 8) {
            char* end = nullptr;
            const double t = ::strtod(p, &end);
            if (end == p || t < 0.5) break;
            s_fsTestT[s_fsTestCount++] = t;
            p = end;
        }
        if (s_fsTestCount)
            fprintf(stderr, "[tetris] fs test: %d toggle(s)\n", s_fsTestCount);
        else
            fprintf(stderr, "[tetris] bad TETRIS_FS_TEST '%s' (want 't1 t2 ...' seconds)\n", e);
    }

    // --- The window (libgamewindow's uiCreateWindow verbatim) ---------------
    NSRect rect = NSMakeRect(0, 0, (CGFloat)winW, (CGFloat)winH);
    NSUInteger style = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
        NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable;
    s_window = [[TetrisWindow alloc] initWithContentRect:rect
                styleMask:style
                backing:NSBackingStoreBuffered
                defer:NO];
    // The contents handler's title (empty = untitled; the handler docs'
    // contract). libgamewindow's uiCreateWindow took the title as a parameter
    // ("Tetris"); the handler's title() is the same string now.
    const std::string title = contents->title();
    if (!title.empty())
        [s_window setTitle:[NSString stringWithUTF8String:title.c_str()]];
    // The green button (full screen) is part of this window's contract; the
    // custom transition hooks below (customWindowsTo*FullScreenForWindow:)
    // animate it.
    [s_window setCollectionBehavior:NSWindowCollectionBehaviorFullScreenPrimary];
    [s_window center];

    TetrisView* view = [[TetrisView alloc] initWithFrame:rect];
    [view setAutoresizingMask:NSViewWidthSizable | NSViewHeightSizable];
    [s_window setContentView:view];
    // Where the pinned old frame no longer covers a grown window, the window
    // background shows through. Match the renderer's clear color (0x101018 in
    // frontend/renderer.cpp) so the gap during a resize is seamless.
    [s_window setBackgroundColor:[NSColor colorWithSRGBRed:16.0/255.0 green:16.0/255.0 blue:24.0/255.0 alpha:1.0]];

    s_delegate = [[TetrisWinDelegate alloc] init];
    [s_window setDelegate:s_delegate];

    // --- The Metal presentation layer, created and installed HERE, on the
    // MAIN thread, BEFORE the window is shown.
    // diag/metaltest3 (a per-variable bisection against a known-green
    // control window) proved that a CAMetalLayer which is (a) created off
    // the main thread, or (b) installed from a dispatch_async main-queue
    // block (with or without an explicit CATransaction commit), is NEVER
    // composited into the window: every presented frame is skipped
    // (presentedTime 0) and the window stays black, even though the
    // drawable textures fill up fine. The control's pattern — layer created
    // and attached by direct calls on the main thread — presents. The
    // overlay (game thread) picks the layer up from the content view in its
    // init; it only draws into it and presents.
    // Layer properties mirror the old platformInit (the 'props' bisection
    // phase proved them harmless): backing-scale contents, drawableSize in
    // device pixels, vsync, constraint layout, ResizeAspect contents gravity
    // (PERMANENT — see the set below and the full-screen block comment),
    // the window's colorspace. framebufferOnly stays NO (the default): the
    // screenshot readback blits the drawable texture into a buffer, and
    // Metal forbids blit SOURCES that are framebuffer-only.
    id<MTLDevice> device = MTLCreateSystemDefaultDevice();
    if (device == nil)
        throw std::runtime_error(
            "WindowCocoa: MTLCreateSystemDefaultDevice returned nil "
            "(no Metal device)");
    CAMetalLayer* layer = [CAMetalLayer layer];
    [layer setDevice:device];
    [layer setPixelFormat:MTLPixelFormatBGRA8Unorm];
    [layer setContentsScale:[s_window backingScaleFactor]];
    [layer setDrawableSize:CGSizeMake(winW * [s_window backingScaleFactor],
                                      winH * [s_window backingScaleFactor])];
    [layer setDisplaySyncEnabled:YES];
    [layer setLayoutManager:[CAConstraintLayoutManager layoutManager]];
    [layer setAutoresizingMask:kCALayerWidthSizable | kCALayerHeightSizable];
    // PERMANENT: the layer scales its contents to fit the bounds (aspect
    // preserved, centered) whenever contents and bounds disagree — a
    // mid-flight resize, or a full-screen transition in which the model
    // size is final while the visible bounds still animate. Any such
    // mismatch shows a centered, letterboxed frame (the window's
    // background fills the bars — it matches the clear color), never a
    // corner-pinned stale one; the normal in-flight-resize look.
    // Steady state has contents == bounds, so the fit is exactly 1:1.
    [layer setContentsGravity:kCAGravityResizeAspect];
    if (s_window.colorSpace)
        [layer setColorspace:s_window.colorSpace.CGColorSpace];
    // No implicit animations on the geometry keys: on a resize/zoom the
    // layer's bounds/position must snap with the window frame (the Metal
    // content is re-rendered at the new size, not animated) — with the
    // default actions the CA animation would lag the window server's
    // frame for large jumps and show a stale, mis-sized frame.
    [layer setActions:@{@"bounds": [NSNull null],
                        @"position": [NSNull null],
                        @"contentsScale": [NSNull null]}];
    // Opt the content view into layer-backing and install the layer.
    [view setWantsLayer:YES];
    [view setLayer:layer];
    layer.frame = view.bounds;

    updatePixelSize();

    // --- The native graphics context hook (the libpurist addition) ----------
    // device = the id<MTLDevice> above (the overlay retains it); the "scene
    // texture" slot = the NSView — the overlay derives its CAMetalLayer
    // ([view layer]) and the NSWindow ([view window]) from there in its own
    // init, which runs on the GAME thread (MakeMetal + the command queue are
    // created there, never here; see SkiaMetalOverlay::init). Called once —
    // the windowed backend's size is read live, there is no scene texture to
    // re-point (unlike WindowWin32's driveFrame).
    // (The device's original +1 from MTLCreateSystemDefaultDevice is kept
    // until process exit, mirroring libgamewindow: the layer and the overlay
    // each hold their own retains.)
    contents->setNativeGraphicsContext((void*)device, (void*)view,
                                       s_pxW.load(), s_pxH.load());

    [s_window makeKeyAndOrderFront:s_app];
    [s_window makeFirstResponder:view];
    [s_app activateIgnoringOtherApps:YES];

    updatePixelSize();

    // The single display this backend offers: the mode is the initial window
    // size (POINTS). The threaded mode never negotiates (chooseMode is
    // bypassed); getDisplays() exists for the platform's provider contract.
    display = std::make_shared<CocoaDisplay>();
    display->setMode(std::make_shared<CocoaMode>(winW, winH));
}

void WindowCocoa::Impl::shutdown() {
    if (s_self == this) s_self = nullptr;
    // MRC teardown: the window and the delegate were alloc/init'ed (+1) in
    // init() — release them here. The content view and the CAMetalLayer are
    // owned by the window (setContentView:/setLayer: took ownership), so
    // releasing the window releases them; the overlay holds its own retains
    // of the device/view handles it adopted through setNativeGraphicsContext
    // (and releases them in its own shutdown, on the game thread, BEFORE
    // main() destroys this backend — the game thread is joined first).
    // The menu / NSApp are AppKit-owned (sharedApplication is never
    // released); their +1s live until process exit, mirroring libgamewindow.
    if (s_delegate != nil) { [s_delegate release]; s_delegate = nil; }
    if (s_window != nil) { [s_window release]; s_window = nil; }
    heldKeys.clear();
}

// One event-loop iteration: the libgamewindow main loop body (uiPumpEvents +
// the per-pump repaintSynchronous) in one place — the event loop calls
// processFd once per iteration, and the NSApp pump's deadline paces it to
// ~60 Hz.
void WindowCocoa::Impl::pumpFrame() {
    // Transition watchdog (see s_fsAnimStartT): if the space switch
    // (didEnter/didExit) never arrives within duration + 1.5 s of
    // startCustomAnimation*, the transition is stuck: abort it and restore the
    // window to a usable state.
    if (g_fsPhase != 0 && s_fsAnimStartT > 0 &&
        CACurrentMediaTime() - s_fsAnimStartT > s_fsAnimDuration + 1.5) {
        fsLog("watchdog: space switch never came, aborting transition");
        s_fsAnimStartT = -1.0;
        fsAbortTransition();
    }
    // Second watchdog: AppKit went quiet — no startCustomAnimation* (which
    // would arm the guard above) and no did*/didFailTo* ever arrived, so the
    // transition is neither completing nor failing: g_fsPhase stays nonzero
    // and the freeze gate drops every game frame. A healthy transition is
    // done ~1.2 s after windowWill(Enter|Exit)FullScreen:; at 4 s force the
    // abort path, which restores the window to a usable windowed state
    // (idempotent with a late AppKit callback).
    if (g_fsPhase != 0 && s_fsBeginT > 0 &&
        CACurrentMediaTime() - s_fsBeginT > 4.0) {
        fsLog("watchdog: no AppKit callbacks, aborting transition");
        s_fsBeginT = -1.0;
        fsAbortTransition();
    }
    // Zoom-out AND zoom-in: make the content TRACK the animating window
    // (block comment (d)). Poll the window's CURRENT content size into
    // s_pxW/s_pxH every pump, so the per-pump onFrameSync below renders the
    // scene at the size the window has right now: every presented frame's
    // aspect equals the animating bounds' aspect (ResizeAspect fits it 1:1,
    // no letterbox), the picture's aspect changes gradually with the window
    // (windowed <-> full screen), and the last animation frame is already the
    // final one — no rescale jump when the space switch lands.
    if (g_fsPhase != 0 && s_window != nil) {
        updatePixelSize();
        // DIAGNOSTIC (temporary): catch the transient "small window near the
        // bottom-left origin" state. In the normal zoom the origin only reaches
        // (0,0) when the window is already ~1800 wide, so origin<60 && width<1300
        // fires ONLY on the glitch.
        NSRect fr = [s_window frame];
        if (fr.origin.x < 60 && fr.origin.y < 60 && fr.size.width < 1300) {
            char b[160];
            snprintf(b, sizeof(b), "GLITCH near-origin org=%.0f,%.0f frame=%gx%g",
                     fr.origin.x, fr.origin.y, fr.size.width, fr.size.height);
            fsLog(b);
        }
    }
    // Test hook (see s_fsTestT): toggleFullScreen: at each scheduled time —
    // the programmatic twin of the green button (the same custom transition).
    // Deferred while a transition is still in flight (g_fsPhase != 0), so a
    // pending toggle can never race the one in progress.
    if (s_fsTestCount > 0 && s_window != nil) {
        const double now = [NSDate timeIntervalSinceReferenceDate];
        if (s_fsTestT0 < 0) s_fsTestT0 = now;
        if (s_fsTestStep < s_fsTestCount &&
            now - s_fsTestT0 >= s_fsTestT[s_fsTestStep] && g_fsPhase == 0) {
            fsLog("fs test: toggle");
            [s_window toggleFullScreen:nil];
            ++s_fsTestStep;
        }
        // 1 Hz heartbeat while the fs test is armed: proves the main thread
        // (and this pump) is still alive between transition events — if a
        // log gap has heartbeats in it, the main thread was free and the
        // missing event was never delivered; without them, the main thread
        // was wedged.
        static double s_fsBeat = 0.0;
        if (now - s_fsBeat >= 1.0) {
            s_fsBeat = now;
            fsLog("fs test: heartbeat");
        }
    }
    // One autorelease pool per pump turn (the reference drains per
    // iteration; the event loop has no pool of its own).
    @autoreleasepool {
        NSDate* deadline = [NSDate dateWithTimeIntervalSinceNow:kFrameBudgetMs / 1000.0];
        NSEvent* e;
        while ((e = [NSApp nextEventMatchingMask:NSEventMaskAny
                     untilDate:deadline
                     inMode:NSDefaultRunLoopMode
                     dequeue:YES]) != nil) {
            [NSApp sendEvent:e];
        }
    }
    // The per-pump synchronous repaint (the libgamewindow main loop's
    // repaintSynchronous(pw, ph) role): repaintSynchronous is a NO-OP when
    // the buffer is already at this size (early return), so this only does
    // work on an actual size change — including a full-screen transition's
    // animating sizes (windowDidResize: is suppressed there; this
    // pump-driven call is the repaint driver, block comment (d)). Every wait
    // in the handshake is bounded, so the main thread can never wedge.
    if (contents != nullptr)
        contents->onFrameSync(s_pxW.load(), s_pxH.load());
}

// Key delivery (TetrisView's keyDown:/keyUp: reach the Impl through s_self):
// the layoutCode is the xkb keysym the kVK_* code translates to
// (KVKKeysymTable.h's kvkToKeysym — the unified key-delivery code space every
// backend delivers), the rawCode the kVK_* hardware code. The held-key set
// stays keyed on the kVK code (the dedup is layout-independent). The modifiers
// come from the event's flag mask; the LED state is not tracked (like
// WindowWin32).
void WindowCocoa::Impl::onKeyDown(NSEvent* event) {
    const unsigned short code = (unsigned short)[event keyCode];
    if (keyboardHandler == nullptr) {
        // No handler: still track the held code so the release matches.
        heldKeys.insert(code);
        return;
    }
    purist::input::Modifiers mods;
    const NSEventModifierFlags flags = [event modifierFlags];
    mods.ctrl  = (flags & NSEventModifierFlagControl) != 0;
    mods.alt   = (flags & NSEventModifierFlagOption) != 0;
    mods.shift = (flags & NSEventModifierFlagShift) != 0;
    purist::input::Leds leds;  // the LED state is not tracked here
    // insert() reports whether the code was new: the system's auto-repeat
    // re-fires keyDown: for a key that is already down — only the first
    // press is a fresh press (repeat == false); the game implements its own
    // key repeater.
    const bool repeat = !heldKeys.insert(code).second;
    keyboardHandler->onKeyPress(keyboard,
                                macos::kvkToKeysym(code, mods.shift),
                                (purist::input::RawCode)code, mods, leds, repeat);
}

void WindowCocoa::Impl::onKeyUp(NSEvent* event) {
    const unsigned short code = (unsigned short)[event keyCode];
    if (keyboardHandler == nullptr) {
        heldKeys.erase(code);
        return;
    }
    purist::input::Modifiers mods;
    const NSEventModifierFlags flags = [event modifierFlags];
    mods.ctrl  = (flags & NSEventModifierFlagControl) != 0;
    mods.alt   = (flags & NSEventModifierFlagOption) != 0;
    mods.shift = (flags & NSEventModifierFlagShift) != 0;
    purist::input::Leds leds;
    if (heldKeys.erase(code) != 0)
        keyboardHandler->onKeyRelease(keyboard,
                                      macos::kvkToKeysym(code, mods.shift),
                                      (purist::input::RawCode)code, mods, leds);
}

void WindowCocoa::Impl::flushHeldKeys() {
    // The window stopped being key (focus lost to another app / a Space
    // switch): the key-ups of still-held keys are NOT guaranteed to arrive —
    // flush them so the game's "held" state cannot go stale.
    if (keyboardHandler != nullptr) {
        purist::input::Modifiers mods;  // no modifier state is reported on focus-out
        purist::input::Leds leds;
        for (unsigned short code : heldKeys)
            keyboardHandler->onKeyRelease(keyboard,
                                          macos::kvkToKeysym(code, false),
                                          (purist::input::RawCode)code, mods, leds);
    }
    heldKeys.clear();
}

// ---------------------------------------------------------------------------
//  CocoaMode / CocoaDisplay
// ---------------------------------------------------------------------------
const Mode& CocoaDisplay::getMode() const {
    return *mode;
}

void CocoaDisplay::setMode(std::shared_ptr<Mode> mode) {
    this->mode = std::move(mode);
}

// ---------------------------------------------------------------------------
//  WindowCocoa
// ---------------------------------------------------------------------------
WindowCocoa::WindowCocoa(std::shared_ptr<DisplayContentsHandler> contents,
                         std::shared_ptr<purist::input::KeyboardHandler> keyboardHandler)
    : impl(std::make_unique<Impl>(std::move(contents), std::move(keyboardHandler))) {
    try {
        impl->init();
    } catch (...) {
        impl->shutdown();
        throw;
    }
}

WindowCocoa::~WindowCocoa() {
    impl->shutdown();
}

DisplayPlatform WindowCocoa::getPlatform() const {
    return DisplayPlatform::WindowCocoa;
}

GraphicsBackend WindowCocoa::getBackend() const {
    return GraphicsBackend::Metal;
}

std::vector<std::shared_ptr<Display>> WindowCocoa::getDisplays() const {
    return { impl->display };
}

std::vector<EventHandle> WindowCocoa::getEventHandles() {
    // Cocoa event handles aren't file descriptors: the NSApp events are
    // pumped inside processFd, so there is nothing for the event loop to
    // poll.
    return {};
}

void WindowCocoa::processFd(std::vector<EventHandle>::iterator& iter) {
    (void)iter;
    impl->pumpFrame();
}

void WindowCocoa::updateHardware() {
    // No-op: the window size is read live (windowDidResize) each pump, so
    // there is no hardware configuration to refresh.
}

int WindowCocoa::getPollTimeout() {
    // The frame budget cap (the Cocoa event loop does not poll — the NSApp
    // pump paces itself — but the value documents the backend's cadence).
    return kFrameBudgetMs;
}

bool WindowCocoa::shouldQuit() {
    // The user closed the window (windowShouldClose: set the flag): the
    // event loop stops as if stop() had been called. The game-end path
    // (quit key / smoke test) stops the loop the other way round — through
    // the frontend's weak_ptr<Platform> -> platform->stop().
    return s_quit.load();
}

std::shared_ptr<DeviceClassProvider> createVisualProvider(
        std::shared_ptr<DisplayContentsHandler> displayContentsHandler,
        GraphicsBackend backend, DisplayPlatform platform,
        std::shared_ptr<purist::input::KeyboardHandler> keyboardHandler) {
    if (platform == DisplayPlatform::WindowCocoa) {
        if (backend == GraphicsBackend::Metal) {
            return std::make_shared<WindowCocoa>(displayContentsHandler, keyboardHandler);
        }
        // The WindowCocoa display platform presents the Metal Skia overlay's
        // drawable directly; only the Metal graphics backend is supported.
        throw std::logic_error(
            "The WindowCocoa display platform only supports the Metal graphics backend");
    }
    throw std::logic_error("The WindowCocoa display platform isn't available in this build");
}

}  // namespace purist::graphics
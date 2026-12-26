// ============================================================================
//  The WindowWin32 display backend (Windows).
//  ---------------------------------------------------------------------------
//  A never-flickering, freely resizable Direct3D 11 window via DirectComposition
//  — a port of libgamewindow's win32 window layer (platform/win32/window.cpp),
//  itself a port of the "noflicker_directx_window" proof of concept. Its window
//  class, swap-chain configuration and per-resize present sequence are preserved
//  verbatim; only the renderer is swapped: libgamewindow's bgfx/ANGLE renderer
//  hooks become libpurist's graphics stack. The Skia overlay on ANGLE-over-D3D11
//  renders the scene into the scene texture (an EGL pbuffer over it, adopted
//  through DisplayContentsHandler::setNativeGraphicsContext), and this backend
//  blits that texture to the composition swap chain's back buffer and presents it
//  on the same D3D11 immediate context. The frame handover stays a no-op.
//
//  WHY THIS WINDOW DOES NOT FLICKER (the POC's design, kept exactly):
//  - The window has no GDI redirection surface (WS_EX_NOREDIRECTIONBITMAP); what
//    you see is the composition swap chain (FLIP_SEQUENTIAL, 2 back buffers,
//    B8G8R8A8, AlphaMode IGNORE) bound to the window through a DirectComposition
//    target/visual, created between the window's construction and its ShowWindow.
//  - The full-window scene texture is written every frame by a full-screen blit
//    quad from the scene texture (the renderer's render target).
//  - On resize the new-size frame is rendered and presented BEFORE WM_NCCALCSIZE
//    returns, so the window frame and its content land in the same compositor
//    update; the swap chain is resized (ResizeBuffers) only after the GPU has
//    finished the new scene, with the Intel output's vblank waited in between
//    when the system has an Intel GPU ("immediate" rendering on Intel is still
//    not immediate).
//
//  ORDER OF A RESIZE FRAME: driveFrame only re-creates the scene texture; the
//  swap chain keeps its old size while the scene is rendered. The blit then
//  waits for the GPU, runs ResizeBuffers, draws the one quad and presents, so
//  that nothing slow happens between ResizeBuffers and Present.
//
//  Threading: a single window on a single (UI) thread; the game runs on that
//  thread, driven from this backend's frame pump (processFd) — mirroring
//  libgamewindow's callback model and the GTK4 backend's onRender flow. All
//  D3D11 calls (the renderer's ANGLE draws, the blit, ResizeBuffers, Present)
//  happen on one thread; there is no cross-thread D3D here. The blit's draw is
//  GPU-ordered after the renderer's draws of the same frame (same immediate
//  context), so D3D11's command ordering is the sync — no extra fence.
//
//  Lifetime: this backend owns the factory, the device, the immediate context,
//  the swap chain, the scene texture (+SRV/RTV) and the blit pipeline. The
//  ANGLE overlay (via the contents handler) AddRefs the device and the scene
//  texture and releases them at its own shutdown (which the frontend runs —
//  shutdownNow() — before this backend is destroyed).
// ============================================================================

#ifndef WINVER
#define WINVER 0x0603
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0603
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>

#include <d3d11.h>
#include <dxgi1_2.h>
#include <dxgi1_4.h>
#include <dcomp.h>
#include <d3dcompiler.h>

#include "WindowWin32.h"

#include <purist/graphics/DisplayContentsHandler.h>
#include <purist/graphics/TargetSurface.h>
#include <purist/graphics/VisualProvider.h>
#include <purist/input/KeyboardHandler.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace purist::graphics {

namespace {

constexpr const wchar_t* kClassName = L"TetrisNoFlickerWindow";
constexpr UINT kResizeTestTimer = 1;
// POC: INTEL_VENDOR_ID.
constexpr UINT kIntelVendorId = 0x8086;
// The default window/scene size (the contents handler may propose another via
// chooseMode; TETRIS_WINDOW_SIZE drives that on the frontend side).
constexpr uint32_t kDefaultW = 640, kDefaultH = 640;
// The frame budget (ms): the same 16 ms libgamewindow's uiPumpEvents(0.016) and
// the GTK4 backend's frame pump use.
constexpr int kFrameBudgetMs = 16;

// POC: TextureVertex (GraphicContents.h) — position + texture coordinate.
struct BlitVertex {
    float x, y, z, tx, ty;
};

// POC: FullScreenImageGraphicContents::getVertices — a full-frame quad in NDC,
// uv (0,0) top-left, written as the two triangles of a TRIANGLE LIST (the
// topology blitToSwapChain binds) — deliberately not a strip (a strip over this
// data would generate a degenerate triangle and alternating winding).
const BlitVertex kBlitVerts[6] = {
    {-1.0f,  1.0f, 0.0f, 0.0f, 0.0f},
    { 1.0f,  1.0f, 0.0f, 1.0f, 0.0f},
    { 1.0f, -1.0f, 0.0f, 1.0f, 1.0f},
    {-1.0f, -1.0f, 0.0f, 0.0f, 1.0f},
    { 1.0f, -1.0f, 0.0f, 1.0f, 1.0f},
    {-1.0f,  1.0f, 0.0f, 0.0f, 0.0f},
};

// POC: the full-screen image shader, verbatim (DrawTriangle compiles it with
// D3DCompile2 at ps_4_0/vs_4_0, D3DCOMPILE_DEBUG).
const char* kBlitShaderSrc =
    "Texture2D txDiffuse : register( t0 );\n"
    "SamplerState samLinear : register( s0 );\n"
    "\n"
    "struct VSInput {\n"
    "\tfloat4 position : POSITION;\n"
    "\tfloat2 Tex  : TEXCOORD0;\n"
    "};\n"
    "struct PSInput {\n"
    "\tfloat4 position : SV_POSITION;\n"
    "\tfloat2 Tex  : TEXCOORD0;\n"
    "};\n"
    "PSInput VSMain(VSInput input) {\n"
    "\tPSInput output;\n"
    "\toutput.position = input.position;\n"
    "\toutput.Tex = input.Tex;\n"
    "\treturn output;\n"
    "}\n"
    "float4 PSMain(PSInput input) : SV_TARGET {\n"
    "\t return txDiffuse.Sample( samLinear, input.Tex );\n"
    "}\n";

// POC: the blit's clear color (DrawTriangle); the quad covers the whole frame,
// so it is only insurance against an undefined back buffer.
const float kClearColor[4] = {0.0f, 0.2f, 0.4f, 1.0f};

std::wstring toWide(const char* s) {
    if (s == nullptr || *s == '\0') return std::wstring();
    const int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
    if (n <= 1) return std::wstring();
    std::wstring w((size_t)n - 1, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s, -1, &w[0], n - 1);
    return w;
}

std::wstring toWide(const std::string& s) {
    return toWide(s.c_str());
}

// Per-Monitor V2 DPI awareness (libgamewindow's uiInit): the window, the swap
// chain and the scene texture are sized in real device pixels (no virtualized
// scaling). SetProcessDpiAwarenessContext is Windows 10 1703+; fall back to the
// process-wide SetProcessDPIAware on older systems. The functions are looked up
// at run time (in user32.dll — GetModuleHandleW(nullptr) is our own .exe, where
// the lookup returns null) so the .exe still starts on systems that lack them.
// Must run before any window is created.
void setDpiAwareness() {
    typedef BOOL (WINAPI* SetDpiCtxFn)(HANDLE);
    typedef BOOL (WINAPI* SetDpiAwareFn)(void);
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    SetDpiCtxFn setCtx = user32 ? (SetDpiCtxFn)(void*)GetProcAddress(user32, "SetProcessDpiAwarenessContext") : nullptr;
    if (setCtx != nullptr) {
        setCtx((HANDLE)(intptr_t)-4);  // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
    } else {
        SetDpiAwareFn setAware = user32 ? (SetDpiAwareFn)(void*)GetProcAddress(user32, "SetProcessDPIAware") : nullptr;
        if (setAware != nullptr) setAware();
    }
}

// The three present sequences this backend uses (see the file header).
enum class PresentMode {
    // Present(1, 0): a vsync-paced flip that updates the displayed content.
    Normal,
    // The POC's resize pair: syncIntelOutput(), Present(0, RESTART) (discard
    // outstanding queued presents, queue a frame ASAP), release the back-buffer
    // refs, Present(1, DO_NOT_SEQUENCE) (block until the frame has scanned out).
    Resize,
    // Run just before a resize's ResizeBuffers: the current scene is presented
    // with the SAME POC pair as Resize (the RESTART discards the in-flight flip
    // of the previous Normal present). (Drain is currently disabled — see
    // driveFrame's EXPERIMENT note.)
    Drain,
};

}  // namespace

// The single window's backend state. wndProc (a file-scope function below)
// reaches it through s_self (single window, single thread), mirroring
// libgamewindow's global window state.
struct WindowWin32::Impl {
    std::shared_ptr<DisplayContentsHandler> contents;
    std::shared_ptr<purist::input::KeyboardHandler> keyboardHandler;
    // The stateless platform-neutral Keyboard the backend forwards its key
    // events through (libpurist's KeyboardHandler callbacks take a Keyboard&).
    purist::input::Keyboard keyboard;

    // The concrete display type (as the GTK4 backend keeps its GTK4Display):
    // init() sets the negotiated mode through Win32Display::setMode, which the
    // Display base does not declare — a windowed backend isn't fixed to a
    // hardware mode.
    std::shared_ptr<Win32Display> display;
    std::shared_ptr<TargetSurface> targetSurface;

    HWND hwnd = nullptr;
    HINSTANCE hinst = nullptr;

    // DXGI / D3D11 (owned by this backend). Factory2:
    // CreateSwapChainForComposition is an IDXGIFactory2 method (it inherits the
    // factory1 enum used below).
    IDXGIFactory2* factory = nullptr;
    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* dctx = nullptr;
    IDXGISwapChain1* swapChain = nullptr;  // composition swap chain
    uint32_t scW = 0, scH = 0;             // current swap chain (back buffer) size
    uint32_t sceneW = 0, sceneH = 0;       // current scene texture size
    // Event query: tells when the GPU has finished the commands issued so far.
    ID3D11Query* gpuDone = nullptr;

    // The full-window scene texture (this backend owns the storage): the
    // renderer renders the scene into it (the ANGLE pbuffer wraps it), the blit
    // samples it (sceneSrv) and scales it to the full frame. (Re)created on
    // every resize (driveFrame) and at init.
    ID3D11Texture2D* sceneTex = nullptr;
    ID3D11ShaderResourceView* sceneSrv = nullptr;
    ID3D11RenderTargetView* sceneRtv = nullptr;

    // The blit pipeline — the POC's DrawTriangle resources, created once at init
    // (the POC recreates them on every resize; they are size-independent).
    ID3D11Buffer* blitVb = nullptr;
    ID3D11InputLayout* blitLayout = nullptr;
    ID3D11VertexShader* blitVs = nullptr;
    ID3D11PixelShader* blitPs = nullptr;
    ID3D11SamplerState* blitSampler = nullptr;
    // The blit's own blend/rasterizer state — it draws on the immediate context
    // right after the renderer and must not inherit the renderer's (see
    // createBlitPipeline).
    ID3D11BlendState* blitBlend = nullptr;
    ID3D11RasterizerState* blitRs = nullptr;

    // DirectComposition binding: window -> target -> visual -> swap chain.
    IDCompositionDevice* dcomp = nullptr;
    IDCompositionTarget* target = nullptr;
    IDCompositionVisual* visual = nullptr;

    // Intel workaround (POC): "immediate" rendering on Intel is not actually
    // immediate — a manual WaitForVBlank between the render and the present of
    // a resize frame avoids flicker on Intel displays.
    IDXGIAdapter* intelAdapter = nullptr;
    IDXGIOutput* intelOutput = nullptr;
    std::vector<IDXGIAdapter*> adapters;

    // Window state.
    uint32_t pxW = 0, pxH = 0;             // current client size (device pixels)
    bool shown = false;                    // ShowWindow is deferred to the first pump
    bool presentedOnce = false;            // a frame has been presented
    bool frameDrivenThisPump = false;      // a resize frame was driven during the drain
    bool quitRequested = false;            // WM_CLOSE / WM_QUIT / the quit key

    // Input. VKs currently held down: WM_KEYDOWN also fires on the system's key
    // auto-repeat, but only the first press is a fresh press (repeat == false);
    // the game implements its own key repeater.
    std::set<UINT> heldKeys;

    bool d3dDead = false;           // device lost: stop rendering / presenting
    int resizeTestStep = -1;        // TETRIS_RESIZE_TEST (>= 0 while active)

    explicit Impl(std::shared_ptr<DisplayContentsHandler> contents,
                  std::shared_ptr<purist::input::KeyboardHandler> keyboardHandler);
    ~Impl();

    void init();
    void shutdown();

    // Negotiate the window size (the single default mode + chooseMode, as the
    // GTK4 backend does).
    std::shared_ptr<Mode> negotiateMode();

    // D3D11 setup.
    bool createD3DCore();                       // factory, adapters, device, query, blit pipeline
    bool createSceneTexture(uint32_t w, uint32_t h);
    bool createSwapChain(uint32_t w, uint32_t h);
    bool createBlitPipeline();
    void releaseD3D();

    // Intel workaround.
    void lookForIntelOutput();
    void syncIntelOutput();

    // Presentation.
    void waitForGpu();
    bool resizeSwapChainToScene();
    bool blitToSwapChain(PresentMode mode);
    bool checkPresentHr(const char* what, HRESULT hr);

    // DirectComposition.
    bool dcompBind(HWND hwnd);
    void dcompUnbind();

    // The frame pump (the libgamewindow uiPumpEvents role) and the frame drive.
    void pumpFrame();
    void driveFrame();

    // TEMP-TEST resize hook.
    void resizeTestTick();

    // Key delivery (the GTK4 callback pattern).
    void onWndKeyDown(WPARAM vk);
    void onWndKeyUp(WPARAM vk);
    void onWndKillFocus();
};

// ---------------------------------------------------------------------------
//  Win32TargetSurface
// ---------------------------------------------------------------------------
// The target the contents handler draws into. The ANGLE overlay renders into the
// scene texture the backend owns (not into a CPU-mapped buffer), so this surface
// only reports the scene texture's size/stride; getMappedBuffer() is null (the
// overlay ignores the target's contents).
// Defined here rather than at the bottom of the file: Impl::init() constructs
// it, and a class must be complete at its point of use.
class Win32TargetSurface : public TargetSurface {
public:
    explicit Win32TargetSurface(WindowWin32::Impl* impl) : m_impl(impl) {}
    uint32_t getWidth() const override { return m_impl->sceneW; }
    uint32_t getHeight() const override { return m_impl->sceneH; }
    uint32_t getStride() const override { return m_impl->sceneW * 4; }
    uint32_t getNativeHandle() const override { return 0; }
    NativeHandleType getNativeHandleType() const override { return NativeHandleType::None; }
    uint8_t* getMappedBuffer() const override { return nullptr; }
private:
    WindowWin32::Impl* m_impl;
};

// The single window's Impl (wndProc reaches it through this; single window,
// single thread). Set in the Impl constructor, cleared in the destructor.
static WindowWin32::Impl* s_self = nullptr;

// ---------------------------------------------------------------------------
//  WndProc
// ---------------------------------------------------------------------------
// (Defined after Impl so it can call the Impl methods; registered as the window
// class's wndProc. Reaches the Impl through s_self.)
LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    WindowWin32::Impl* self = s_self;
    switch (msg) {
        case WM_KEYDOWN:
            if (self != nullptr) self->onWndKeyDown(wParam);
            break;
        case WM_KEYUP:
            if (self != nullptr) self->onWndKeyUp(wParam);
            break;
        case WM_KILLFOCUS:
            if (self != nullptr) self->onWndKillFocus();
            break;
        case WM_TIMER:
            if (wParam == kResizeTestTimer && self != nullptr) self->resizeTestTick();
            return 0;

        case WM_CLOSE:
            // Q / Esc / the window close button (Alt+F4): do not destroy the
            // window now — set the flag; the event loop stops (shouldQuit) and
            // the destructor performs the clean shutdown (the renderer is torn
            // down before the D3D resources go away).
            if (self != nullptr) self->quitRequested = true;
            return 0;

        case WM_DPICHANGED: {
            // Per-Monitor V2: move/resize the window to the rect Windows
            // suggests (expressed in the old DPI's units); the re-scaled size
            // arrives as WM_NCCALCSIZE and takes the usual resize path.
            const RECT* suggested = (const RECT*)lParam;
            SetWindowPos(hwnd, nullptr, suggested->left, suggested->top,
                         suggested->right - suggested->left,
                         suggested->bottom - suggested->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }

        case WM_NCCALCSIZE: {
            if (self == nullptr)
                return DefWindowProcW(hwnd, msg, wParam, lParam);
            // Use the result of DefWindowProc's WM_NCCALCSIZE handler to get the
            // upcoming client rect (POC). Technically, when wParam is TRUE, lParam
            // points to NCCALCSIZE_PARAMS, but its first member is a RECT with the
            // same meaning as the one lParam points to when wParam is FALSE.
            DefWindowProcW(hwnd, msg, wParam, lParam);
            RECT* rect = (RECT*)lParam;
            if (rect->right > rect->left && rect->bottom > rect->top) {
                const uint32_t w = (uint32_t)(rect->right - rect->left);
                const uint32_t h = (uint32_t)(rect->bottom - rect->top);
                self->pxW = w; self->pxH = h;
                if (w != self->scW || h != self->scH || !self->presentedOnce) {
                    // Never-flicker ordering (POC): the new-size frame is rendered
                    // and presented BEFORE this handler returns, so the window
                    // frame and its content land in the same compositor update.
                    // The window still has its old size while this message is being
                    // handled, so whatever we present before returning is ready when
                    // the new size takes effect. The two calls below are deliberately
                    // in this order: first the slow part (game + scene, into an
                    // offscreen texture), then the fast part (GPU wait,
                    // ResizeBuffers, quad, present).
                    //
                    // (This also fires during CreateWindowExW — inside init(),
                    // before the swap chain exists; it is created at the window's
                    // real client size after the window. Both the device and the
                    // swap chain are therefore guarded, exactly as libgamewindow's
                    // frameDriver/swapChain-null guard was.)
                    if (self->device != nullptr && self->swapChain != nullptr) {
                        self->driveFrame();
                        self->frameDrivenThisPump = true;
                        if (self->blitToSwapChain(PresentMode::Resize))
                            self->presentedOnce = true;
                    }
                }
            }
            // We're never preserving the client area, so we always return 0.
            return 0;
        }

        case WM_DESTROY:
            // Destroy the DirectComposition context properly, so that the window
            // fades away beautifully (POC).
            if (self != nullptr) self->dcompUnbind();
            return 0;

        default:
            break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

// ---------------------------------------------------------------------------
//  WindowWin32::Impl
// ---------------------------------------------------------------------------
WindowWin32::Impl::Impl(std::shared_ptr<DisplayContentsHandler> contents,
                        std::shared_ptr<purist::input::KeyboardHandler> keyboardHandler)
    : contents(std::move(contents)), keyboardHandler(std::move(keyboardHandler)) {
    s_self = this;
}

WindowWin32::Impl::~Impl() {
    if (s_self == this) s_self = nullptr;
}

std::shared_ptr<Mode> WindowWin32::Impl::negotiateMode() {
    // A windowed backend isn't fixed to a hardware mode: the modes list holds
    // exactly one mode — the default window size — with supportsCustom == true,
    // so the contents handler may propose its own size (the window is then
    // created at it).
    std::shared_ptr<Mode> defaultMode = std::make_shared<Win32Mode>(kDefaultW, kDefaultH);
    std::list<std::shared_ptr<Mode>> modes;
    modes.push_back(defaultMode);
    if (contents == nullptr)
        return defaultMode;
    std::shared_ptr<Mode> chosen = contents->chooseMode(modes, true);
    if (chosen == nullptr)
        throw std::logic_error("chooseMode returned a null mode");
    return chosen;
}

void WindowWin32::Impl::init() {
    // Per-Monitor V2 DPI awareness — must run before any window is created.
    setDpiAwareness();

    // D3D11 core: factory, adapters (+ the Intel vblank sync), device, immediate
    // context, the GPU-done query and the blit pipeline. No swap chain yet — it
    // is created at the window's real client size below (the POC creates it at
    // 1x1 and resizes from the first WM_NCCALCSIZE; we create it at the real
    // client size — the same first frame, without the detour).
    if (!createD3DCore())
        throw std::runtime_error("WindowWin32: D3D11 setup failed");

    // The scene texture at the default size, then hand the device + texture to
    // the contents handler: the ANGLE-over-D3D11 Skia overlay builds its EGL
    // stack over the device and wraps the texture in an EGL pbuffer (the
    // renderer's platformInit role). This MUST run before negotiateMode:
    // chooseMode initializes the renderer, which needs the overlay's
    // GrDirectContext/SkSurface to exist.
    if (!createSceneTexture(kDefaultW, kDefaultH)) {
        releaseD3D();
        throw std::runtime_error("WindowWin32: scene texture creation failed");
    }
    sceneW = kDefaultW; sceneH = kDefaultH;
    contents->setNativeGraphicsContext(device, sceneTex, sceneW, sceneH);

    // Negotiate the window size (chooseMode → renderer init).
    std::shared_ptr<Mode> mode = negotiateMode();
    display = std::make_shared<Win32Display>();
    display->setMode(mode);

    // The target surface the contents handler draws into (it reports the scene
    // texture's size; the ANGLE overlay renders into the texture itself).
    targetSurface = std::make_shared<Win32TargetSurface>(this);

    // Register the window class (POC: extra pointer, arrow cursor, no background
    // brush — nothing is ever GDI-painted) and create the window at the chosen
    // size, with WS_EX_NOREDIRECTIONBITMAP (all presentation is through
    // DirectComposition). Not shown yet: ShowWindow is deferred to the first
    // pump (the first frame is presented there, as in libgamewindow).
    hinst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = wndProc;
    wc.cbClsExtra = sizeof(void*);  // POC: "Extra pointer"
    wc.hInstance = hinst;
    // UNICODE is not defined here, so IDC_ARROW expands to the ANSI string
    // literal "32512" — build the wide ordinal explicitly.
    wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    wc.lpszClassName = kClassName;
    if (wc.hCursor == nullptr || RegisterClassExW(&wc) == 0) {
        const DWORD err = GetLastError();
        releaseD3D();
        throw std::runtime_error("WindowWin32: cannot register the window class");
        (void)err;
    }

    hwnd = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP, kClassName,
                           toWide(contents->title()).c_str(),
                           WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                           (int)mode->getWidth(), (int)mode->getHeight(),
                           nullptr, nullptr, hinst, nullptr);
    if (hwnd == nullptr) {
        UnregisterClassW(kClassName, hinst);
        releaseD3D();
        throw std::runtime_error("WindowWin32: CreateWindowEx failed");
    }

    // The window's real client size (it has borders/titlebar): the scene texture
    // and the swap chain are sized in device pixels of the client area, not the
    // outer mode size. If it differs from the default scene texture, re-create +
    // re-point the overlay (the renderer's platformResize role).
    RECT cr = {};
    GetClientRect(hwnd, &cr);
    const uint32_t cw = (uint32_t)(cr.right - cr.left);
    const uint32_t ch = (uint32_t)(cr.bottom - cr.top);
    pxW = cw; pxH = ch;
    if (cw != sceneW || ch != sceneH) {
        if (!createSceneTexture(cw, ch)) {
            sceneW = 0; sceneH = 0;
            DestroyWindow(hwnd); hwnd = nullptr;
            UnregisterClassW(kClassName, hinst);
            releaseD3D();
            throw std::runtime_error("WindowWin32: scene texture re-creation failed");
        }
        sceneW = cw; sceneH = ch;
        contents->setNativeGraphicsContext(device, sceneTex, sceneW, sceneH);
    }

    // The composition swap chain at the real client size (the POC's config).
    if (!createSwapChain(cw, ch)) {
        DestroyWindow(hwnd); hwnd = nullptr;
        UnregisterClassW(kClassName, hinst);
        releaseD3D();
        throw std::runtime_error("WindowWin32: swap chain creation failed");
    }

    // The DirectComposition binding: between the window's construction and
    // showing it (as in the POC).
    if (!dcompBind(hwnd)) {
        DestroyWindow(hwnd); hwnd = nullptr;
        UnregisterClassW(kClassName, hinst);
        releaseD3D();
        throw std::runtime_error("WindowWin32: DirectComposition binding failed");
    }

    // TEMP-TEST (mirrors the GTK4 backend): TETRIS_RESIZE_TEST grows the window
    // 640->1240 in steps (like a drag), then maximizes (big grow) and restores
    // (big shrink back) to exercise both directions.
    if (std::getenv("TETRIS_RESIZE_TEST") != nullptr) {
        resizeTestStep = 0;
        SetTimer(hwnd, kResizeTestTimer, 100, nullptr);
    }

    // ShowWindow is deferred to the first pumpFrame (the first frame is presented
    // there, before the window becomes visible).
}

void WindowWin32::Impl::shutdown() {
    if (hwnd != nullptr) {
        if (resizeTestStep >= 0) {
            KillTimer(hwnd, kResizeTestTimer);
            resizeTestStep = -1;
        }
        // WM_DESTROY (dispatched inside DestroyWindow) unbinds the
        // DirectComposition context.
        DestroyWindow(hwnd);
        hwnd = nullptr;
        UnregisterClassW(kClassName, hinst);
    }
    // The renderer (and the ANGLE overlay's reference to the device + scene
    // texture) is already torn down — the frontend runs shutdownNow() before the
    // backend is destroyed. The device is released here, along with everything
    // else.
    releaseD3D();
}

// --- Intel workaround: port of the POC's D3DContextBase logic -------------
// (POC: "If there is an Intel adapter in the system, we have to synchronize
//  with it manually, because we can face flickering instead. No idea, why,
//  but 'immediate' rendering on Intel GPU is still not immediate.")

void WindowWin32::Impl::lookForIntelOutput() {
    if (intelOutput != nullptr) { intelOutput->Release(); intelOutput = nullptr; }
    if (intelAdapter != nullptr) {
        IDXGIOutput* output = nullptr;
        for (UINT i = 0; intelAdapter->EnumOutputs(i, &output) != DXGI_ERROR_NOT_FOUND; i++) {
            DXGI_OUTPUT_DESC desc = {};
            if (SUCCEEDED(output->GetDesc(&desc)) && desc.Monitor != nullptr) {
                intelOutput = output;  // keep the ref (POC: the first output with a monitor)
                break;
            }
            output->Release();
        }
    }
}

// POC: called between the draw and the swap chain Present of a resize frame.
void WindowWin32::Impl::syncIntelOutput() {
    if (intelOutput != nullptr) intelOutput->WaitForVBlank();
}

// Present/resize error policy (POC's checkDeviceRemoved): a removed/reset device
// is logged and rendering stops (recovery would mean recreating the device +
// swap chain; the process is exiting anyway via the quit path);
// DXGI_STATUS_OCCLUDED (the window is fully covered) is normal and ignored;
// anything else is logged.
bool WindowWin32::Impl::checkPresentHr(const char* what, HRESULT hr) {
    if (hr == DXGI_STATUS_OCCLUDED) return true;
    if (SUCCEEDED(hr)) return true;
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) {
        fprintf(stderr, "[tetris] %s: device lost (0x%08X)\n", what, (unsigned)hr);
        d3dDead = true;
        return false;
    }
    fprintf(stderr, "[tetris] %s failed: 0x%08X\n", what, (unsigned)hr);
    return false;
}

// --- D3D11 setup (POC's D3DContextBase + D3DContext constructors) ----------

bool WindowWin32::Impl::createD3DCore() {
    HRESULT hr = CreateDXGIFactory2(0, IID_PPV_ARGS(&factory));
    if (FAILED(hr) || factory == nullptr) {
        fprintf(stderr, "[tetris] CreateDXGIFactory2 failed: 0x%08X\n", (unsigned)hr);
        return false;
    }

    // Look for the adapters (and specifically an Intel GPU) in the system
    // (POC: stop enumerating once Intel is found).
    IDXGIAdapter* adapter = nullptr;
    for (UINT i = 0; factory->EnumAdapters(i, &adapter) != DXGI_ERROR_NOT_FOUND; i++) {
        DXGI_ADAPTER_DESC desc = {};
        if (FAILED(adapter->GetDesc(&desc))) { adapter->Release(); continue; }
        adapters.push_back(adapter);
        if (desc.VendorId == kIntelVendorId) {
            intelAdapter = adapter;
            adapter = nullptr;
            break;
        }
    }
    // POC: the constructor's first reposition() calls lookForIntelOutput — do
    // the same so the vblank sync is active from the first frame.
    lookForIntelOutput();

    // Create the D3D device (POC: hardware driver, BGRA support, the default
    // feature level list).
    hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                           D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
                           D3D11_SDK_VERSION, &device, nullptr, &dctx);
    if (FAILED(hr) || device == nullptr || dctx == nullptr) {
        fprintf(stderr, "[tetris] D3D11CreateDevice failed: 0x%08X\n", (unsigned)hr);
        return false;
    }

    // The marker used by waitForGpu(). Created once: a resize must not spend
    // time creating objects.
    const D3D11_QUERY_DESC qd = {D3D11_QUERY_EVENT, 0};
    hr = device->CreateQuery(&qd, &gpuDone);
    if (FAILED(hr) || gpuDone == nullptr) {
        fprintf(stderr, "[tetris] CreateQuery(EVENT) failed: 0x%08X\n", (unsigned)hr);
        return false;
    }

    if (!createBlitPipeline()) return false;
    return true;
}

// The blit pipeline — the POC's DrawTriangle, with the per-frame resource
// creation hoisted to init: the POC re-compiles the shaders and re-creates the
// vertex buffer on every resize; the HLSL and the vertices are size-independent,
// so they are created once. (The presentation logic — per-frame back-buffer RTV,
// clear, draw, present sequence — stays POC-exact in blitToSwapChain().)
bool WindowWin32::Impl::createBlitPipeline() {
    ID3DBlob* ps = nullptr, *psErr = nullptr;
    ID3DBlob* vs = nullptr, *vsErr = nullptr;
    bool ok = false;
    HRESULT hr;

    do {
        // POC: the pixel shader is compiled first.
        hr = D3DCompile2(kBlitShaderSrc, std::strlen(kBlitShaderSrc), nullptr, nullptr, nullptr,
                         "PSMain", "ps_4_0", D3DCOMPILE_DEBUG, 0, 0, nullptr, 0, &ps, &psErr);
        if (FAILED(hr) || ps == nullptr) {
            fprintf(stderr, "[tetris] blit pixel shader compile failed: 0x%08X%s%s\n",
                    (unsigned)hr,
                    psErr != nullptr ? ": " : "",
                    psErr != nullptr ? (const char*)psErr->GetBufferPointer() : "");
            break;
        }
        hr = device->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &blitPs);
        if (FAILED(hr) || blitPs == nullptr) {
            fprintf(stderr, "[tetris] CreatePixelShader failed: 0x%08X\n", (unsigned)hr);
            break;
        }

        hr = D3DCompile2(kBlitShaderSrc, std::strlen(kBlitShaderSrc), nullptr, nullptr, nullptr,
                         "VSMain", "vs_4_0", D3DCOMPILE_DEBUG, 0, 0, nullptr, 0, &vs, &vsErr);
        if (FAILED(hr) || vs == nullptr) {
            fprintf(stderr, "[tetris] blit vertex shader compile failed: 0x%08X%s%s\n",
                    (unsigned)hr,
                    vsErr != nullptr ? ": " : "",
                    vsErr != nullptr ? (const char*)vsErr->GetBufferPointer() : "");
            break;
        }
        hr = device->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &blitVs);
        if (FAILED(hr) || blitVs == nullptr) {
            fprintf(stderr, "[tetris] CreateVertexShader failed: 0x%08X\n", (unsigned)hr);
            break;
        }

        // POC: the input layout (POSITION @ 0, TEXCOORD @ 12 — BlitVertex's layout).
        const D3D11_INPUT_ELEMENT_DESC elems[2] = {
            { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0,  0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,    0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        };
        hr = device->CreateInputLayout(elems, 2, vs->GetBufferPointer(), vs->GetBufferSize(), &blitLayout);
        if (FAILED(hr) || blitLayout == nullptr) {
            fprintf(stderr, "[tetris] CreateInputLayout failed: 0x%08X\n", (unsigned)hr);
            break;
        }

        // POC: the full-screen quad vertex buffer.
        D3D11_BUFFER_DESC bd = {};
        bd.ByteWidth = (UINT)sizeof(kBlitVerts);
        bd.Usage = D3D11_USAGE_DEFAULT;
        bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        bd.StructureByteStride = sizeof(BlitVertex);
        D3D11_SUBRESOURCE_DATA svd = {};
        svd.pSysMem = kBlitVerts;
        hr = device->CreateBuffer(&bd, &svd, &blitVb);
        if (FAILED(hr) || blitVb == nullptr) {
            fprintf(stderr, "[tetris] blit vertex buffer creation failed: 0x%08X\n", (unsigned)hr);
            break;
        }

        // The POC's shader declares `SamplerState samLinear : register(s0)` but
        // never binds a sampler object (it relies on the slot default); bind an
        // explicit linear sampler so the intent is unambiguous.
        D3D11_SAMPLER_DESC ssd = {};
        ssd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        ssd.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
        ssd.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
        ssd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        ssd.ComparisonFunc = D3D11_COMPARISON_NEVER;
        ssd.MaxLOD = D3D11_FLOAT32_MAX;
        hr = device->CreateSamplerState(&ssd, &blitSampler);
        if (FAILED(hr) || blitSampler == nullptr) {
            fprintf(stderr, "[tetris] CreateSamplerState failed: 0x%08X\n", (unsigned)hr);
            break;
        }

        // The blit runs on the immediate context immediately after the renderer's
        // draws of the same frame, so it inherits whatever pipeline state the
        // renderer left bound — including a rasterizer state with face culling.
        // Bind the blit's own state so the quad's coverage never depends on the
        // renderer's: no culling, no scissor, and an opaque copy (the blit
        // replaces the back buffer; it must not blend with the #003366 clear
        // underneath, whatever alpha the scene carries).
        D3D11_RASTERIZER_DESC rd = {};
        rd.FillMode = D3D11_FILL_SOLID;
        rd.CullMode = D3D11_CULL_NONE;
        rd.FrontCounterClockwise = FALSE;
        rd.DepthClipEnable = TRUE;
        rd.ScissorEnable = FALSE;
        rd.AntialiasedLineEnable = FALSE;
        hr = device->CreateRasterizerState(&rd, &blitRs);
        if (FAILED(hr) || blitRs == nullptr) {
            fprintf(stderr, "[tetris] CreateRasterizerState failed: 0x%08X\n", (unsigned)hr);
            break;
        }

        D3D11_BLEND_DESC bl = {};
        bl.RenderTarget[0].BlendEnable = FALSE;
        bl.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
        bl.RenderTarget[0].DestBlend = D3D11_BLEND_ZERO;
        bl.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
        bl.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
        bl.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ZERO;
        bl.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
        bl.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        hr = device->CreateBlendState(&bl, &blitBlend);
        if (FAILED(hr) || blitBlend == nullptr) {
            fprintf(stderr, "[tetris] CreateBlendState failed: 0x%08X\n", (unsigned)hr);
            break;
        }

        ok = true;
    } while (false);

    if (ps != nullptr) ps->Release();
    if (psErr != nullptr) psErr->Release();
    if (vs != nullptr) vs->Release();
    if (vsErr != nullptr) vsErr->Release();
    if (!ok) {
        if (blitVb != nullptr) { blitVb->Release(); blitVb = nullptr; }
        if (blitLayout != nullptr) { blitLayout->Release(); blitLayout = nullptr; }
        if (blitVs != nullptr) { blitVs->Release(); blitVs = nullptr; }
        if (blitPs != nullptr) { blitPs->Release(); blitPs = nullptr; }
        if (blitSampler != nullptr) { blitSampler->Release(); blitSampler = nullptr; }
        if (blitBlend != nullptr) { blitBlend->Release(); blitBlend = nullptr; }
        if (blitRs != nullptr) { blitRs->Release(); blitRs = nullptr; }
    }
    return ok;
}

// (Re)create the full-window scene texture — the surface the renderer renders
// the scene into, and the blit's source:
//   sceneRtv — the renderer's render target (the ANGLE pbuffer wraps sceneTex);
//   sceneSrv — the blit's source (t0).
// This backend owns the storage; the texture is (re)created on every resize
// (driveFrame) and at init. R8G8B8A8_UNORM: the format the ANGLE/Skia scene is
// rendered in (the pbuffer config's RGBA8888).
bool WindowWin32::Impl::createSceneTexture(uint32_t w, uint32_t h) {
    if (sceneRtv != nullptr) { sceneRtv->Release(); sceneRtv = nullptr; }
    if (sceneSrv != nullptr) { sceneSrv->Release(); sceneSrv = nullptr; }
    if (sceneTex != nullptr) { sceneTex->Release(); sceneTex = nullptr; }

    D3D11_TEXTURE2D_DESC td = {};
    td.Width = w;
    td.Height = h;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    HRESULT hr = device->CreateTexture2D(&td, nullptr, &sceneTex);
    if (FAILED(hr) || sceneTex == nullptr) {
        fprintf(stderr, "[tetris] scene texture creation failed: 0x%08X\n", (unsigned)hr);
        return false;
    }
    D3D11_SHADER_RESOURCE_VIEW_DESC svd = {};
    svd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    svd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    svd.Texture2D.MipLevels = 1;
    hr = device->CreateShaderResourceView(sceneTex, &svd, &sceneSrv);
    if (FAILED(hr) || sceneSrv == nullptr) {
        fprintf(stderr, "[tetris] scene SRV creation failed: 0x%08X\n", (unsigned)hr);
        return false;
    }
    hr = device->CreateRenderTargetView(sceneTex, nullptr, &sceneRtv);
    if (FAILED(hr) || sceneRtv == nullptr) {
        fprintf(stderr, "[tetris] scene RTV creation failed: 0x%08X\n", (unsigned)hr);
        return false;
    }
    return true;
}

bool WindowWin32::Impl::createSwapChain(uint32_t w, uint32_t h) {
    // The POC's configuration, verbatim:
    //   FLIP_SEQUENTIAL + 2 buffers — the back buffer's contents survive until
    //   presented (no flicker; the screenshot readback sees the frame about to
    //   be presented);
    //   B8G8R8A8 + AlphaMode IGNORE — an opaque composition window.
    DXGI_SWAP_CHAIN_DESC1 scd = {};
    scd.Width = w;
    scd.Height = h;
    scd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    scd.SampleDesc.Count = 1;
    scd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scd.BufferCount = 2;
    scd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    scd.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    HRESULT hr = factory->CreateSwapChainForComposition(device, &scd, nullptr, &swapChain);
    if (FAILED(hr) || swapChain == nullptr) {
        fprintf(stderr, "[tetris] CreateSwapChainForComposition failed: 0x%08X\n", (unsigned)hr);
        return false;
    }
    scW = w; scH = h;
    return true;
}

// Block until the GPU has finished everything issued so far on the immediate
// context.
//
// Why this is needed: D3D11 calls only queue work. The renderer's draws and
// Draw() return while the GPU may still be busy. The resize present pair waits
// for a vblank, which is not the same as waiting for the rendering: it is enough
// when the frame is one textured quad (as in the POC), but a full Skia scene may
// still be rendering when WM_NCCALCSIZE returns. The window would then take its
// new size before the matching frame is ready.
//
// How it works: End() on an EVENT query puts a marker into the command stream,
// and GetData() returns S_OK once the GPU has passed it. ANGLE draws through this
// same immediate context, so the marker also covers the renderer's work. This
// stalls the CPU, so it is used only on a size change.
void WindowWin32::Impl::waitForGpu() {
    if (gpuDone == nullptr) return;
    dctx->End(gpuDone);
    // Flags 0 (not D3D11_ASYNC_GETDATA_DONOTFLUSH) lets GetData flush the command
    // buffer; without a flush the marker might never reach the GPU and the loop
    // would not end. S_FALSE means "not yet"; an error (device removed) also ends
    // the loop. SwitchToThread gives up the time slice without the delay of a
    // timed Sleep.
    while (dctx->GetData(gpuDone, nullptr, 0, 0) == S_FALSE) SwitchToThread();
}

// Bring the swap chain to the size of the scene texture. Called only after the
// scene at the new size has been rendered, so that nothing slow happens between
// ResizeBuffers and the present.
//
// The order of a resize step matters:
//   1. render the scene into the new-size texture  (slow; the swap chain is not touched)
//   2. wait for the GPU                            (slow part is now done)
//   3. ResizeBuffers, one quad, present            (fast, like the POC)
bool WindowWin32::Impl::resizeSwapChainToScene() {
    if (scW == sceneW && scH == sceneH) return true;
    waitForGpu();
    // (POC: DXGI_FORMAT_UNKNOWN keeps the existing format,
    // DXGI_SWAP_CHAIN_FLAG_GDI_COMPATIBLE as in reposition.)
    HRESULT hr = swapChain->ResizeBuffers(0, sceneW, sceneH, DXGI_FORMAT_UNKNOWN,
                                          DXGI_SWAP_CHAIN_FLAG_GDI_COMPATIBLE);
    if (!checkPresentHr("ResizeBuffers", hr)) return false;
    scW = sceneW; scH = sceneH;
    // POC: re-find the Intel output on every resize (the window may have crossed
    // a monitor boundary).
    lookForIntelOutput();
    return true;
}

// Blit the scene texture to the swap chain's back buffer — the POC's
// DrawTriangle (a full-screen quad sampling the texture) plus this backend's
// present (see PresentMode).
bool WindowWin32::Impl::blitToSwapChain(PresentMode mode) {
    if (d3dDead || swapChain == nullptr || dctx == nullptr ||
        device == nullptr || sceneSrv == nullptr) {
        return false;
    }
    if (mode != PresentMode::Drain && !resizeSwapChainToScene()) return false;

    // POC: the full-screen image state (viewport, vertex buffer, shaders,
    // texture, input layout, topology) — plus this backend's own blend and
    // rasterizer state: this draw shares the renderer's immediate context, so
    // anything not bound here is whatever the renderer left behind.
    D3D11_VIEWPORT vp = {};
    vp.MinDepth = 0.0f;
    vp.MaxDepth = 1.0f;
    vp.Width = (float)scW;
    vp.Height = (float)scH;
    dctx->RSSetViewports(1u, &vp);
    const FLOAT blendFactor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    dctx->OMSetBlendState(blitBlend, blendFactor, 0xffffffff);
    dctx->RSSetState(blitRs);
    const UINT stride = sizeof(BlitVertex);
    const UINT offset = 0;
    dctx->IASetVertexBuffers(0, 1, &blitVb, &stride, &offset);
    dctx->PSSetShader(blitPs, nullptr, 0);
    dctx->VSSetShader(blitVs, nullptr, 0);
    dctx->PSSetShaderResources(0, 1, &sceneSrv);
    dctx->PSSetSamplers(0, 1, &blitSampler);
    dctx->IASetInputLayout(blitLayout);
    // kBlitVerts holds two independently-written triangles, so the topology must
    // be a list (a strip would read the same six vertices as four triangles — one
    // degenerate and two of each winding — so with culling still bound, only one
    // survived and half the window stayed on the clear colour).
    dctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    // POC: "After this point and before swapChain->Present(), we should render as
    // fast as possible." D3D11 flip model: always buffer 0.
    ID3D11Resource* bb = nullptr;
    ID3D11RenderTargetView* rtv = nullptr;
    HRESULT hr = swapChain->GetBuffer(0, IID_PPV_ARGS(&bb));
    if (FAILED(hr) || bb == nullptr) {
        return checkPresentHr("GetBuffer", hr);
    }
    hr = device->CreateRenderTargetView(bb, nullptr, &rtv);
    if (FAILED(hr) || rtv == nullptr) {
        bb->Release();
        return checkPresentHr("CreateRenderTargetView(blit)", hr);
    }

    dctx->ClearRenderTargetView(rtv, kClearColor);
    dctx->OMSetRenderTargets(1, &rtv, nullptr);  // POC: no depth for the blit
    // Re-bind the scene SRV immediately before the draw. The scene texture is
    // written by ANGLE's own D3D11 context (a different immediate context on the
    // same device); empirically the binding made earlier in this function samples
    // that cross-context content as zero, while a fresh PSSetShaderResources right
    // before the draw samples it correctly.
    dctx->PSSetShaderResources(0, 1, &sceneSrv);
    dctx->Draw(6, 0);

    if (mode == PresentMode::Normal) {
        if (!checkPresentHr("Present", swapChain->Present(1, 0))) {
            bb->Release();
            rtv->Release();
            return false;
        }
    } else {
        // Resize and Drain both take the POC pair: sync with the Intel output,
        // then discard outstanding queued presents and queue the frame ASAP.
        syncIntelOutput();
        if (!checkPresentHr(mode == PresentMode::Resize ? "Present(RESTART)" : "Present(drain RESTART)",
                            swapChain->Present(0, DXGI_PRESENT_RESTART))) {
            bb->Release();
            rtv->Release();
            return false;
        }
    }
    // POC: release the back buffer + its RTV after the (first) present — the
    // driver holds its own references until the present completes.
    bb->Release();
    rtv->Release();

    if (mode != PresentMode::Normal) {
        // POC: wait for a vblank to really make sure our frame is ready before
        // the window finishes resizing (Resize) / before the caller's
        // ResizeBuffers runs (Drain).
        return checkPresentHr(mode == PresentMode::Resize ? "Present(DO_NOT_SEQUENCE)" : "Present(drain DON)",
                              swapChain->Present(1, DXGI_PRESENT_DO_NOT_SEQUENCE));
    }
    return true;
}

// --- DirectComposition ------------------------------------------------------

// The DCompContext creation/destruction is fundamentally asymmetric (POC): the
// resources are cleaned up in WM_DESTROY, but the binding is created between the
// construction of the window and showing it.
bool WindowWin32::Impl::dcompBind(HWND hwnd) {
    HRESULT hr = DCompositionCreateDevice(nullptr, IID_PPV_ARGS(&dcomp));
    if (FAILED(hr)) {
        fprintf(stderr, "[tetris] DCompositionCreateDevice failed: 0x%08X\n", (unsigned)hr);
        return false;
    }
    hr = dcomp->CreateTargetForHwnd(hwnd, FALSE, &target);
    if (FAILED(hr)) {
        fprintf(stderr, "[tetris] CreateTargetForHwnd failed: 0x%08X\n", (unsigned)hr);
        return false;
    }
    hr = dcomp->CreateVisual(&visual);
    if (FAILED(hr)) {
        fprintf(stderr, "[tetris] CreateVisual failed: 0x%08X\n", (unsigned)hr);
        return false;
    }
    hr = target->SetRoot(visual);
    if (FAILED(hr)) {
        fprintf(stderr, "[tetris] SetRoot failed: 0x%08X\n", (unsigned)hr);
        return false;
    }
    hr = visual->SetContent(swapChain);
    if (FAILED(hr)) {
        fprintf(stderr, "[tetris] SetContent failed: 0x%08X\n", (unsigned)hr);
        return false;
    }
    hr = dcomp->Commit();
    if (FAILED(hr)) {
        fprintf(stderr, "[tetris] DComp Commit failed: 0x%08X\n", (unsigned)hr);
        return false;
    }
    return true;
}

void WindowWin32::Impl::dcompUnbind() {
    if (visual != nullptr) { visual->Release(); visual = nullptr; }
    if (target != nullptr) { target->Release(); target = nullptr; }
    if (dcomp != nullptr) { dcomp->Release(); dcomp = nullptr; }
}

// Release everything createD3DCore()/createSceneTexture()/createSwapChain()
// created (and driveFrame() re-created). Order: the scene texture's views before
// the texture, the swap chain after (a last in-flight flip is waited out first,
// bounded — a flip completes by the next vsync), the device last — the POC's
// destructor order, plus the scene + blit resources.
void WindowWin32::Impl::releaseD3D() {
    if (sceneRtv != nullptr) { sceneRtv->Release(); sceneRtv = nullptr; }
    if (sceneSrv != nullptr) { sceneSrv->Release(); sceneSrv = nullptr; }
    if (sceneTex != nullptr) { sceneTex->Release(); sceneTex = nullptr; }
    if (blitVb != nullptr) { blitVb->Release(); blitVb = nullptr; }
    if (blitLayout != nullptr) { blitLayout->Release(); blitLayout = nullptr; }
    if (blitVs != nullptr) { blitVs->Release(); blitVs = nullptr; }
    if (blitPs != nullptr) { blitPs->Release(); blitPs = nullptr; }
    if (blitSampler != nullptr) { blitSampler->Release(); blitSampler = nullptr; }
    if (blitBlend != nullptr) { blitBlend->Release(); blitBlend = nullptr; }
    if (blitRs != nullptr) { blitRs->Release(); blitRs = nullptr; }
    if (gpuDone != nullptr) { gpuDone->Release(); gpuDone = nullptr; }
    if (swapChain != nullptr) { swapChain->Release(); swapChain = nullptr; }
    if (dctx != nullptr) { dctx->Release(); dctx = nullptr; }
    if (device != nullptr) { device->Release(); device = nullptr; }
    if (intelOutput != nullptr) { intelOutput->Release(); intelOutput = nullptr; }
    for (IDXGIAdapter* a : adapters) if (a != nullptr) a->Release();
    adapters.clear();
    intelAdapter = nullptr;
    if (factory != nullptr) { factory->Release(); factory = nullptr; }
    scW = 0; scH = 0;
    sceneW = 0; sceneH = 0;
    d3dDead = true;
}

// TEMP-TEST (mirrors the GTK4 backend): TETRIS_RESIZE_TEST grows the window
// 640->1240 in steps (like a drag), then maximizes (big grow) and restores
// (big shrink back) to exercise both directions.
void WindowWin32::Impl::resizeTestTick() {
    int step = resizeTestStep;
    switch (step) {
        case 25:  ShowWindow(hwnd, SW_MAXIMIZE); break;  // big grow
        case 27:  ShowWindow(hwnd, SW_RESTORE); break;   // big shrink back
        default:
            if (step >= 0 && step <= 23) {
                const int size = 640 + step * 600 / 23;
                RECT rc = {};
                GetWindowRect(hwnd, &rc);
                SetWindowPos(hwnd, nullptr, rc.left, rc.top, size, size,
                             SWP_NOZORDER | SWP_NOACTIVATE);
            }
    }
    if (++resizeTestStep > 28) {
        resizeTestStep = -1;
        KillTimer(hwnd, kResizeTestTimer);
    }
}

// --- Key delivery (the GTK4 callback pattern) -------------------------------
// The backend forwards the window's key events to the KeyboardHandler: every
// WM_KEYDOWN (with repeat == !heldKeys.insert().second — the system's auto-repeat
// re-fires it for a key that is already down, so only the first press is a fresh
// press), every WM_KEYUP of a held key, and — on WM_KILLFOCUS — the key-ups of
// still-held keys (they are not delivered, so the game's "held" state cannot go
// stale). layoutCode is the virtual-key code, rawCode the hardware scan code; the
// frontend maps the VKs to backend keys itself (TetrisKeyboard in main.cpp).

void WindowWin32::Impl::onWndKeyDown(WPARAM vk) {
    if (keyboardHandler == nullptr) {
        heldKeys.insert((UINT)vk);
        return;
    }
    purist::input::Modifiers mods;
    mods.ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    mods.alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
    mods.shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    purist::input::Leds leds;  // the LED state is not tracked here
    const UINT uVk = (UINT)vk;
    // insert() reports whether the VK was new: the system's auto-repeat re-fires
    // WM_KEYDOWN for a key that is already down — only the first press is a fresh
    // press (repeat == false).
    const bool repeat = !heldKeys.insert(uVk).second;
    const purist::input::RawCode scan = (purist::input::RawCode)MapVirtualKeyW(uVk, MAPVK_VK_TO_VSC);
    keyboardHandler->onKeyPress(keyboard, (purist::input::LayoutCode)uVk, scan, mods, leds, repeat);
}

void WindowWin32::Impl::onWndKeyUp(WPARAM vk) {
    const UINT uVk = (UINT)vk;
    if (keyboardHandler == nullptr) {
        heldKeys.erase(uVk);
        return;
    }
    purist::input::Modifiers mods;
    mods.ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    mods.alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
    mods.shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    purist::input::Leds leds;
    if (heldKeys.erase(uVk) != 0)
        keyboardHandler->onKeyRelease(keyboard, (purist::input::LayoutCode)uVk, 0, mods, leds);
}

void WindowWin32::Impl::onWndKillFocus() {
    // The window lost focus: the key-ups of still-held keys are not delivered —
    // flush them so the game's "held" state cannot go stale.
    if (keyboardHandler != nullptr) {
        purist::input::Modifiers mods;  // no modifier state is reported on focus-out
        purist::input::Leds leds;
        for (UINT vk : heldKeys)
            keyboardHandler->onKeyRelease(keyboard, (purist::input::LayoutCode)vk, 0, mods, leds);
    }
    heldKeys.clear();
}

// --- The frame drive + pump -------------------------------------------------

// Render one frame into the scene texture (the libgamewindow frameDriver role,
// minus the dt — the frontend computes its own). A size change is detected here
// (the renderer's platformResize role): the scene texture is re-created at the
// new client size and the ANGLE overlay re-pointed, BEFORE the draw.
void WindowWin32::Impl::driveFrame() {
    if (d3dDead || device == nullptr || sceneTex == nullptr || contents == nullptr)
        return;
    if (pxW > 0 && pxH > 0 && (pxW != sceneW || pxH != sceneH)) {
        // (Re)create the full-window scene texture at the new client size. Do NOT
        // ClearState() the immediate context: the ANGLE device context renders
        // through this same context, and ANGLE caches its D3D pipeline state — a
        // ClearState() behind its back makes ANGLE skip the re-binds its cache
        // believes are still in place, so every draw after a resize rasterizes
        // into nothing. The swap chain keeps its old size here: it is resized by
        // the blit (resizeSwapChainToScene), after the new scene has been
        // rendered (this function runs before that rendering).
        if (!createSceneTexture(pxW, pxH)) {
            sceneW = 0; sceneH = 0;  // the next frame retries
            return;
        }
        sceneW = pxW; sceneH = pxH;
        // Re-point the ANGLE overlay at the new texture (it releases the old
        // pbuffer/texture reference and adopts the new one).
        contents->setNativeGraphicsContext(device, sceneTex, sceneW, sceneH);
    }
    contents->drawIntoBuffer(display, targetSurface);
    // The ANGLE overlay renders into the scene texture this backend owns; the
    // frame handover is a no-op (takePresentedFrame returns an empty frame,
    // dmaBufFd < 0 — there is no dma-buf on Windows). The blit below reads the
    // scene texture directly.
    contents->takePresentedFrame();
}

// The frame pump (the libgamewindow uiPumpEvents(0.016) role): show the window
// once (deferred), drain the message queue, drive + blit + present one frame
// unless a resize frame already ran during the drain, then sleep the remainder
// of the 16 ms budget.
void WindowWin32::Impl::pumpFrame() {
    const ULONGLONG deadline = GetTickCount64() + (ULONGLONG)kFrameBudgetMs;
    frameDrivenThisPump = false;

    // The window is shown once, here (ShowWindow is deferred from init): the
    // DirectComposition binding is already in place (created between the window's
    // construction and showing it, as in the POC). ShowWindow computes the window
    // frame, which fires WM_NCCALCSIZE — the first frame is rendered + presented
    // there (presentedOnce is still false), so the window becomes visible with
    // its first frame ready.
    if (!shown && hwnd != nullptr) {
        shown = true;
        ShowWindow(hwnd, SW_SHOWNORMAL);
        SetForegroundWindow(hwnd);  // best effort (the console may keep focus)
    }

    // 1) Drain the message queue (DispatchMessage -> wndProc). A resize
    //    (WM_NCCALCSIZE) renders + blits + presents the new-size frame inline,
    //    before the pump continues — the POC's never-flicker ordering.
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) { quitRequested = true; break; }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    // 2) Drive + blit + present one frame unless the pump already did (a resize
    //    frame). Present(1, 0) paces the loop (vsync) and updates the displayed
    //    content. The FIRST frame takes the POC's resize present sequence
    //    (RESTART + DO_NOT_SEQUENCE) — a plain DO_NOT_SEQUENCE on a freshly
    //    created swap chain is rejected (DXGI_ERROR_INVALID_CALL) until a RESTART
    //    starts the flip state.
    if (!frameDrivenThisPump && !d3dDead && contents != nullptr) {
        driveFrame();
        if (blitToSwapChain(presentedOnce ? PresentMode::Normal : PresentMode::Resize))
            presentedOnce = true;
    }

    // 3) Sleep the remainder of the budget (usually ~0: the vsync present consumed
    //    it) so a fast display / an early-accepted present keeps the loop at ~ the
    //    requested rate.
    const ULONGLONG now = GetTickCount64();
    if (now < deadline) Sleep((DWORD)(deadline - now));
}

// ---------------------------------------------------------------------------
//  Win32Mode / Win32Display
// ---------------------------------------------------------------------------
const Mode& Win32Display::getMode() const {
    return *mode;
}

void Win32Display::setMode(std::shared_ptr<Mode> mode) {
    this->mode = std::move(mode);
}

// ---------------------------------------------------------------------------
//  WindowWin32
// ---------------------------------------------------------------------------
WindowWin32::WindowWin32(std::shared_ptr<DisplayContentsHandler> contents,
                         std::shared_ptr<purist::input::KeyboardHandler> keyboardHandler)
    : impl(std::make_unique<Impl>(std::move(contents), std::move(keyboardHandler))) {
    try {
        impl->init();
    } catch (...) {
        impl->shutdown();
        throw;
    }
}

WindowWin32::~WindowWin32() {
    impl->shutdown();
}

DisplayPlatform WindowWin32::getPlatform() const {
    return DisplayPlatform::WindowWin32;
}

GraphicsBackend WindowWin32::getBackend() const {
    return GraphicsBackend::D3D11;
}

std::vector<std::shared_ptr<Display>> WindowWin32::getDisplays() const {
    return { impl->display };
}

std::vector<EventHandle> WindowWin32::getEventHandles() {
    // Win32 event handles aren't file descriptors: the window's messages are
    // pumped inside processFd, so there is nothing for the event loop to poll.
    return {};
}

void WindowWin32::processFd(std::vector<EventHandle>::iterator& iter) {
    (void)iter;
    impl->pumpFrame();
}

void WindowWin32::updateHardware() {
    // No-op: the window size is read live (WM_NCCALCSIZE) each frame, so there is
    // no hardware configuration to refresh.
}

int WindowWin32::getPollTimeout() {
    // The frame budget cap (the Win32 event loop does not poll — the frame pump
    // paces itself — but the value documents the backend's cadence).
    return kFrameBudgetMs;
}

bool WindowWin32::shouldQuit() {
    return impl->quitRequested;
}

std::shared_ptr<DeviceClassProvider> createVisualProvider(std::shared_ptr<DisplayContentsHandler> displayContentsHandler, GraphicsBackend backend, DisplayPlatform platform, std::shared_ptr<purist::input::KeyboardHandler> keyboardHandler) {
    if (platform == DisplayPlatform::WindowWin32) {
        if (backend == GraphicsBackend::D3D11) {
            return std::make_shared<WindowWin32>(displayContentsHandler, keyboardHandler);
        }
        // The WindowWin32 display platform presents the ANGLE-over-D3D11 Skia
        // overlay's scene; only the D3D11 graphics backend is supported.
        throw std::logic_error("The WindowWin32 display platform only supports the D3D11 graphics backend");
    }
    throw std::logic_error("The WindowWin32 display platform isn't available in this build");
}

}  // namespace purist::graphics
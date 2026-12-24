#pragma once

namespace purist::graphics {

/*
 * The display platform: where the display contents are shown.
 *
 * BareKMSDRM: the application owns the DRM/KMS card directly and every
 * display (connector) is a fullscreen framebuffer that the application
 * modesets and page-flips itself (Linux). This is the only implemented
 * platform.
 *
 * WindowGTK4: the contents are shown in a window inside Wayland or XOrg
 * (GTK4). Isn't implemented yet.
 *
 * WindowCocoa: the contents are shown in a window on macOS (NSWindow with
 * a CAMetalLayer). Isn't implemented yet.
 *
 * WindowWin32: the contents are shown in a window on Windows (HWND with a
 * DXGI swap chain). Isn't implemented yet.
 *
 * The Window* platforms differ from BareKMSDRM in how the graphics mode is
 * chosen (see DisplayContentsHandler::chooseMode): a window can be resized
 * by the user or by the application itself, so the contents handler is
 * told whether it may propose a custom size (supportsCustom == true) or
 * has to pick one of the display's modes (supportsCustom == false).
 */
enum class DisplayPlatform {
    BareKMSDRM,   // Linux DRM/KMS card, fullscreen framebuffers (implemented)
    WindowGTK4,   // A window inside Wayland or XOrg via GTK4 (isn't implemented yet)
    WindowCocoa,  // A window on macOS (isn't implemented yet)
    WindowWin32,  // A window on Windows (isn't implemented yet)
};

}
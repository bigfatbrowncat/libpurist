#pragma once

#include <purist/graphics/Backend.h>

namespace purist::graphics {

/*
 * The platform-specific rendering context.
 *
 * On Linux the implementation owns the EGL display/config/context created
 * from a GBM device (GLES2). On Win32 it will own the Direct3D 11 device
 * and on macOS the Metal device (see the per-platform implementations
 * under src/purist/graphics/{linux,win32,macos}/).
 */
class RenderContext {
public:
    virtual ~RenderContext() = default;

    // The graphics backend this context renders with.
    virtual GraphicsBackend getBackend() const = 0;
};

}
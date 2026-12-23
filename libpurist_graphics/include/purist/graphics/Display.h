#pragma once

#include <cstdint>

#include <purist/graphics/Backend.h>

namespace purist::graphics {

class Mode;

class Display {
public:
    virtual ~Display() = default;
    virtual const Mode& getMode() const = 0;
    // The backend-specific display identifier (the DRM connector id on Linux).
    virtual uint32_t getNativeId() const = 0;
    virtual uint32_t getFramebuffersCount() const = 0;
    // The graphics backend this display is presented with.
    virtual GraphicsBackend getBackend() const = 0;
};

}
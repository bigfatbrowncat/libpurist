#pragma once

#include <cstdint>

#include <purist/graphics/Backend.h>
#include <purist/graphics/DisplayPlatform.h>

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
    // The platform this display belongs to (the same value its backend
    // reports): the contents handler may need it to compensate for a
    // platform's presentation quirks (e.g. the KMS chain's vertical flip).
    virtual DisplayPlatform getPlatform() const = 0;
};

}
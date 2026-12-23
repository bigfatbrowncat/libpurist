#pragma once

#include <memory>

#include <purist/graphics/Backend.h>

namespace purist::graphics {

class TargetSurface;

class FrameBuffer {
public:
    virtual ~FrameBuffer() = default;

    virtual std::shared_ptr<TargetSurface> getTarget() const = 0;
    virtual GraphicsBackend getBackend() const = 0;
};

}
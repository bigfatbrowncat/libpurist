#pragma once

#include <purist/graphics/FrameBuffer.h>

#include "Card.h"
#include "DumbBufferTargetSurfaceImpl.h"

#include "TargetSurfaceBackface.h"

namespace purist::graphics {

class DumbBufferTargetSurfaceImpl;

class FrameBufferImpl : public FrameBuffer {
    // Forbidding object copying
    FrameBufferImpl(const FrameBufferImpl& other) = delete;
    FrameBufferImpl& operator = (const FrameBufferImpl& other) = delete;

private:
    bool added = false;
    const Card& card;

    static std::shared_ptr<TargetSurfaceBackface> target_for(GraphicsBackend backend, const Card& card);
    const std::shared_ptr<TargetSurfaceBackface> target;
    const GraphicsBackend backend;
    
public:
	const uint32_t framebuffer_id = 0;

    FrameBufferImpl(const Card& card, GraphicsBackend backend);
    void createAndAdd(int width, int height);

    std::shared_ptr<TargetSurface> getTarget() const override { return target; }
    std::shared_ptr<TargetSurfaceBackface> getTargetBackface() const { return target; }
    GraphicsBackend getBackend() const override { return backend; }

    void removeAndDestroy();
    virtual ~FrameBufferImpl();
};

}
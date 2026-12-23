#pragma once

#include <cstdint>

namespace purist::graphics {

/*
 * Identifies the kind of the value returned by TargetSurface::getNativeHandle().
 */
enum class NativeHandleType {
    None,   // The surface has no native handle; use getMappedBuffer() or the backend API
    Gem,    // A DRM GEM handle (uint32_t, Linux)
};

class TargetSurface {
public:
	virtual ~TargetSurface() = default;

	virtual uint32_t getWidth() const = 0;
	virtual uint32_t getHeight() const = 0;
	virtual uint32_t getStride() const = 0;
	// The backend-specific native handle of the surface (e.g. a DRM GEM
	// handle on Linux). Only valid if getNativeHandleType() !=
	// NativeHandleType::None.
	virtual uint32_t getNativeHandle() const = 0;
	virtual NativeHandleType getNativeHandleType() const = 0;

	// The CPU-mapped contents of the surface, or nullptr if the backend
	// can't CPU-map the surface (e.g. GPU-rendered surfaces).
    virtual uint8_t* getMappedBuffer() const = 0;
};

}
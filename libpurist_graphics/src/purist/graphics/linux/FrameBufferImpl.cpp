#include "FrameBufferImpl.h"
#include "DumbBufferTargetSurfaceImpl.h"
#include "EGLTargetSurfaceImpl.h"
#include <purist/exceptions.h>
#include <EGL/egl.h>
#include <xf86drmMode.h>

#include <cstring>
#include <cassert>
#include <memory>

namespace purist::graphics {

std::shared_ptr<TargetSurfaceBackface> FrameBufferImpl::target_for(GraphicsBackend backend, const Card& card) {
	if (backend == GraphicsBackend::GLES2) {
		return std::make_shared<EGLTargetSurfaceImpl>(card);
	} else {
		return std::make_shared<DumbBufferTargetSurfaceImpl>(card);
	}
}

FrameBufferImpl::FrameBufferImpl(const Card& card, GraphicsBackend backend)
	: card(card), target(target_for(backend, card)), backend(backend)
{
}

void FrameBufferImpl::createAndAdd(int width, int height) {
	assert(!added);
	target->create(width, height);

	target->makeCurrent();
	target->swap();

	target->lock();
	int ret = drmModeAddFB(card.fd, target->getWidth(), target->getHeight(), 24, 32, target->getStride(),
			target->getNativeHandle(), const_cast<uint32_t*>(&this->framebuffer_id));
	if (ret) {
		throw errcode_exception(-errno, std::string("cannot create framebuffer. ") + strerror(errno));
	}
	target->unlock();
	added = true;
}

void FrameBufferImpl::removeAndDestroy() {
	assert(added);

	int ret = drmModeRmFB(card.fd, framebuffer_id);
	if (ret) {
		throw errcode_exception(-errno, std::string("cannot destroy framebuffer. ") + strerror(errno));
	}

	// Destroying the target
	target->destroy();

	added = false;
}

FrameBufferImpl::~FrameBufferImpl() {
	if (added) {
		removeAndDestroy();
	}
}

}
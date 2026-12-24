#pragma once

#include <purist/graphics/RenderContext.h>

#define GL_GLEXT_PROTOTYPES 1
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>

struct gbm_device;

namespace purist::graphics {

/*
 * The Linux EGL/GLES2 rendering context: it owns the EGL display, config
 * and context created from a GBM device (the former Card::initGL()).
 */
class EGLRenderContext : public RenderContext {
public:
    EGLRenderContext() = default;
    virtual ~EGLRenderContext();

    GraphicsBackend getBackend() const override { return GraphicsBackend::GLES2; }

    // Initializes the EGL display/config/context from the GBM device.
    // Failures are only printed (the caller used to ignore the return
    // value of Card::initGL()), keeping the behavior as before.
    void init(gbm_device* gbmDevice);

    EGLDisplay getEGLDisplay() const { return glDisplay; }
    EGLConfig getEGLConfig() const { return glConfig; }
    EGLContext getEGLContext() const { return glContext; }

private:
    EGLDisplay glDisplay = EGL_NO_DISPLAY;
    EGLConfig glConfig = nullptr;
    EGLContext glContext = EGL_NO_CONTEXT;
};

}
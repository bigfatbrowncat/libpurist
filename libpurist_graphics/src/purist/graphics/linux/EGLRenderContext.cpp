#include "EGLRenderContext.h"

#include <gbm.h>

#include <cassert>
#include <cstdio>
#include <iostream>
#include <vector>

namespace purist::graphics {

static int match_config_to_visual(EGLDisplay egl_display, EGLint visual_id,
                                  const std::vector<EGLConfig>& configs, int count) {

  EGLint id;
  for (int i = 0; i < count; ++i) {
    if (!eglGetConfigAttrib(egl_display, configs[i], EGL_NATIVE_VISUAL_ID, &id))
      continue;
    if (id == visual_id)
      return i;
  }
  return -1;
}

static void EGLAPIENTRY DebugMessageCallback(EGLenum error,
                                         const char *command,
                                         EGLint messageType,
                                         EGLLabelKHR threadLabel,
                                         EGLLabelKHR objectLabel,
                                         const char *message)
{
	if (messageType == EGL_DEBUG_MSG_CRITICAL_KHR || 
		messageType == EGL_DEBUG_MSG_ERROR_KHR) {

		std::cout << "EGL Debug Message:" << std::endl;
		std::cout << "  command: " << std::hex << command << std::endl;
		std::cout << "  messageType: " << std::hex << messageType << std::endl;
		std::cout << "  threadLabel: " << std::hex << threadLabel << std::endl;
		std::cout << "  objectLabel: " << std::hex << objectLabel << std::endl;
		std::cout << "  Message: " << message << std::endl;
	}
}

// Function to set up the EGL KHR debug extension
static void SetupEGLDebug(EGLDisplay display)
{
    // 1. Get the function pointer for eglDebugMessageControlKHR
    PFNEGLDEBUGMESSAGECONTROLKHRPROC eglDebugMessageControlKHR =
        (PFNEGLDEBUGMESSAGECONTROLKHRPROC)eglGetProcAddress("eglDebugMessageControlKHR");

    if (!eglDebugMessageControlKHR) {
        std::cerr << "EGL_KHR_debug extension not available or function pointer not found." << std::endl;
        return;
    }

    // 2. Define the attributes for message control
    // Here we enable all message types (EGL_DEBUG_MSG_CRITICAL_KHR, EGL_DEBUG_MSG_ERROR_KHR,
    // EGL_DEBUG_MSG_WARN_KHR, EGL_DEBUG_MSG_INFO_KHR).
    // An empty attribute list (EGL_NONE) enables all messages if the filter is set to true.
    EGLAttrib attributes[] = {
        EGL_DEBUG_MSG_CRITICAL_KHR, EGL_TRUE,
        EGL_DEBUG_MSG_ERROR_KHR,    EGL_FALSE,
        EGL_DEBUG_MSG_WARN_KHR,     EGL_FALSE,
        EGL_DEBUG_MSG_INFO_KHR,     EGL_FALSE,
        EGL_NONE
    };

    // 3. Register the callback function and set the message control attributes
    EGLint result = eglDebugMessageControlKHR(
        (EGLDEBUGPROCKHR)&DebugMessageCallback,
        attributes // Pass the filter attributes
    );

    if (result != EGL_SUCCESS) {
        std::cerr << "Failed to set EGL debug message control: " << std::hex << eglGetError() << std::endl;
    } else {
        std::cout << "EGL debug callback successfully set." << std::endl;
    }
}

void EGLRenderContext::init(gbm_device* gbmDevice)
{
	EGLint config_attribs[] = {
		EGL_SURFACE_TYPE,     EGL_WINDOW_BIT,
        EGL_RED_SIZE,         8,
		EGL_GREEN_SIZE,       8,
		EGL_BLUE_SIZE,        8,
        EGL_ALPHA_SIZE,       0,
        EGL_RENDERABLE_TYPE,  EGL_OPENGL_ES2_BIT,
        EGL_NONE
	};

	EGLint context_attribs[] = {
		EGL_CONTEXT_CLIENT_VERSION, 	2,
		EGL_NONE
	};

	EGLint major, minor;

	SetupEGLDebug(nullptr);

	if (!eglBindAPI(EGL_OPENGL_ES_API)) {
		printf("failed to bind api EGL_OPENGL_ES_API\n");
		return;
	}


	PFNEGLGETPLATFORMDISPLAYEXTPROC eglGetPlatformDisplayEXT = NULL;
	eglGetPlatformDisplayEXT =
		(PFNEGLGETPLATFORMDISPLAYEXTPROC) eglGetProcAddress("eglGetPlatformDisplayEXT");
	assert(eglGetPlatformDisplayEXT != NULL);

	glDisplay = eglGetPlatformDisplayEXT(EGL_PLATFORM_GBM_KHR, gbmDevice, NULL);
	if (glDisplay == EGL_NO_DISPLAY) {
		printf("eglGetPlatformDisplayEXT() failed\n");
		return;
	}

	SetupEGLDebug(glDisplay);

	if (!eglInitialize(glDisplay, &major, &minor)) {
		printf("eglInitialize() failed\n");
		return;
	}

	printf("EGL Display %p initialized with with EGL version %d.%d\n", glDisplay, major, minor);

	printf("EGL Version \"%s\"\n", eglQueryString(glDisplay, EGL_VERSION));
	printf("EGL Vendor \"%s\"\n", eglQueryString(glDisplay, EGL_VENDOR));
	printf("EGL Extensions \"%s\"\n", eglQueryString(glDisplay, EGL_EXTENSIONS));


	EGLint count = 0;
	eglGetConfigs(glDisplay, NULL, 0, &count);
	std::vector<EGLConfig> configs(count);
	eglGetConfigs(glDisplay, configs.data(), configs.size(), &count);
	assert(count == (EGLint)configs.size());

	EGLint num_config;
	if (!eglChooseConfig(glDisplay, config_attribs, configs.data(), count, &num_config)) {
		printf("failed to choose config: %d\n", num_config);
		return;
	}

	auto config_index = match_config_to_visual(glDisplay, GBM_FORMAT_XRGB8888, configs, num_config);

	glConfig = configs[config_index];

	glContext = eglCreateContext(glDisplay, glConfig, EGL_NO_CONTEXT, context_attribs);
	if (glContext == EGL_NO_CONTEXT) {
		printf("failed to create context\n");
		return;
	}

	// glGetString() needs a *current* context; the one just created isn't
	// current yet (EGLTargetSurfaceImpl::makeCurrent binds it per surface
	// later).  Bind it surface-less just to query the driver's extensions
	// (EGL_KHR_surfaceless_context), then unbind again.
	if (eglMakeCurrent(glDisplay, EGL_NO_SURFACE, EGL_NO_SURFACE, glContext)) {
		const char* glExtensions =
		    reinterpret_cast<const char*>(glGetString(GL_EXTENSIONS));
		printf("GL Extensions: \"%s\"\n", glExtensions != nullptr ? glExtensions : "(null)");
		eglMakeCurrent(glDisplay, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
	} else {
		printf("GL Extensions: unavailable (no current context)\n");
	}
}

EGLRenderContext::~EGLRenderContext() {
	if (eglGetCurrentContext() == glContext) {
		// This will ensure that the context is immediately deleted.
		eglMakeCurrent(glDisplay, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
	}

	if (EGL_NO_CONTEXT != glContext) {
		auto res = eglDestroyContext(glDisplay, glContext);
		if (res != GL_TRUE) {
			std::cout << "eglDestroyContext() returns " << res << std::endl;
		}
		glContext = EGL_NO_CONTEXT;
	}

	if (EGL_NO_DISPLAY != glDisplay) {
		auto res = eglTerminate(glDisplay);
		if (res != GL_TRUE) {
			std::cout << "eglTerminate() returns " << res << std::endl;
		}
		glDisplay = EGL_NO_DISPLAY;
	}
}

}
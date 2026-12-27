project(purist_graphics_skia)

add_library(purist_graphics_skia STATIC
    # Public includes
    include/purist/graphics/skia/DisplayContentsSkia.h
    include/purist/graphics/skia/SkiaOverlay.h

    # Private includes/sources
    src/purist/graphics/skia/DisplayContentsSkia.cpp
    src/purist/graphics/skia/SkiaOverlay.cpp
    src/purist/graphics/skia/SkiaRasterOverlay.cpp
    src/purist/graphics/skia/SkiaRasterOverlay.h
)

# The Skia headers this library publishes require C++20.
target_compile_features(purist_graphics_skia PUBLIC cxx_std_20)
set_property(TARGET purist_graphics_skia PROPERTY POSITION_INDEPENDENT_CODE ON)
target_include_directories(purist_graphics_skia PUBLIC ${purist_graphics_skia_SOURCE_DIR}/include)

# Skia headers (skia-world checkout — SKIA_ROOT/SKIA_LINK_LIBS are set up by
# the root CMakeLists' skia-world section):
#   ${SKIA_ROOT}                Skia headers include each other as "include/..."
#                               and the sources use <include/core/...> and
#                               <modules/skparagraph/...>
#   ${SKIA_ROOT}/include        Skia public headers (<gpu/...>, <core/...>)
#   ${SKIA_ROOT}/include/core   flat public headers (<SkSurface.h>, ...)
#   .../third_party/externals   the bundled ICU, included as
#                               <icu/source/common/unicode/...>
target_include_directories(purist_graphics_skia PUBLIC
    ${SKIA_ROOT}
    ${SKIA_ROOT}/include
    ${SKIA_ROOT}/include/core
    ${SKIA_ROOT}/third_party/externals)

# The Skia static libraries (SKIA_LINK_LIBS: the whole target list from the
# skia-world configure stage, wrapped in --start-group/--end-group on GNU ld)
# are PUBLIC: the executables draw with the Skia API through this library.
# z: Skia is built with skia_use_system_zlib; pthread: Skia's thread
# primitives. (EGL/GLESv2 come from purist_graphics.) On Windows both come
# from the bundled Skia/ANGLE static libs instead (the angle build bundles
# zlib; there is no pthread).
target_link_libraries(purist_graphics_skia PUBLIC 
    purist_graphics
)
# The Skia static libraries are custom-command outputs (the skia-world stage
# builds them). Under the Unix Makefiles generator a bare .a path in
# target_link_libraries becomes a file prerequisite of the final executable,
# but its producing rule lives in another directory's makefile and is not
# loaded when make resolves the link, so the first link dies with
# "No rule to make target .../lib<skia>.a". Passing the same paths as link
# OPTIONS keeps them off CMake's file-dependency graph; the top-level
# add_dependencies(tetris skia-world) orders the Skia build instead (the macOS
# linker resolves the archives regardless of their position on the line). The
# Ninja / VS generators carry the per-file rules (or project references) to
# track these as libraries and keep the usual form.
if(CMAKE_GENERATOR MATCHES "Makefiles")
    target_link_options(purist_graphics_skia PUBLIC ${SKIA_LINK_LIBS})
else()
    target_link_libraries(purist_graphics_skia PUBLIC ${SKIA_LINK_LIBS})
endif()
if(NOT WIN32)
    target_link_libraries(purist_graphics_skia PUBLIC 
        z
        pthread
    )
endif()

# The overlay implementations are selected per Skia backend:
#
#   - vulkan: only SkiaVulkanOverlay is built (headless Ganesh rendering +
#     per-frame dma-buf export). The Vulkan-enabled Skia libraries are built
#     with skia_use_gl=false / skia_use_egl=false, so there is no Skia GL
#     code to link SkiaEGLOverlay.cpp against — the GLES2 case of
#     createSkiaOverlay throws instead (PURIST_SKIA_VULKAN is defined for the
#     library's own sources, and the display backends key off it the same way).
#
#   - angle-dx11 (Windows): only SkiaANGLEOverlay is built (GL/GLES2 on
#     ANGLE over the WindowWin32 display backend's D3D11 device). The
#     angle-enabled Skia libraries bundle ANGLE statically (its EGL/GLES2
#     headers come from the angle2 checkout); the D3D11/DXGI/compiler import
#     libraries the ANGLE device and the blit need come from purist_graphics
#     (PUBLIC) — only d3dcompiler is added here (the blit pipeline compiles
#     its shaders through it).
#
#   - metal (macOS): only SkiaMetalOverlay is built (the GrDirectContext over
#     the WindowCocoa display backend's CAMetalLayer: the per-frame drawable
#     wrap, the synchronous-resize handshake and the screenshot readback).
#     The metal-enabled Skia libraries have no Vulkan/GL backend to drive, so
#     the other overlay cases of createSkiaOverlay throw (PURIST_SKIA_METAL
#     is defined for the library's own sources).
#
#   - gles (default on Linux hosts): only SkiaEGLOverlay is built
#     (EGL/GLES2 through GrGLMakeAssembledGLESInterface). The gles Skia
#     libraries have no Vulkan backend to drive, so SkiaVulkanOverlay is not
#     built and the GraphicsBackend::Vulkan case of createSkiaOverlay throws.
#
# SkiaRasterOverlay is always built (CPU rendering, no GPU API).
#
# PURIST_SKIA_BACKEND selects the Skia libraries to link (see the root
# CMakeLists' skia-world section); this check must mirror that choice.
if(PURIST_SKIA_BACKEND STREQUAL "vulkan")
    target_sources(purist_graphics_skia PRIVATE
        src/purist/graphics/skia/SkiaVulkanOverlay.cpp
        src/purist/graphics/skia/SkiaVulkanOverlay.h
    )
    target_compile_definitions(purist_graphics_skia PRIVATE PURIST_SKIA_VULKAN=1)
    # The Vulkan loader: the Vulkan-enabled Skia libraries and the overlay's
    # scene image + dma-buf export go through it.
    find_package(Vulkan REQUIRED)
    target_link_libraries(purist_graphics_skia PUBLIC Vulkan::Vulkan)
elseif(PURIST_SKIA_BACKEND STREQUAL "angle-dx11")
    target_sources(purist_graphics_skia PRIVATE
        src/purist/graphics/skia/SkiaANGLEOverlay.cpp
        src/purist/graphics/skia/SkiaANGLEOverlay.h
    )
    target_compile_definitions(purist_graphics_skia PRIVATE PURIST_SKIA_ANGLE=1)
    # ANGLE's EGL/GLES2 headers (EGL/egl.h, EGL/eglext.h, EGL/eglext_angle.h,
    # GLES2/gl2.h, GLES3/gl3.h): the angle2 checkout bundled with the Skia
    # checkout. ANGLE's egl.h declares its API through the EGLAPI= macro —
    # define it empty (the static libs carry no import decoration), exactly
    # as libgamewindow's win32 layer does.
    target_include_directories(purist_graphics_skia PRIVATE
        ${SKIA_ROOT}/third_party/externals/angle2/include)
    target_compile_definitions(purist_graphics_skia PRIVATE EGLAPI=)
    # The shader compiler the ANGLE overlay's blit pipeline links through
    # (d3d11/dxgi/dxguid come from purist_graphics, PUBLIC).
    target_link_libraries(purist_graphics_skia PUBLIC d3dcompiler)
elseif(PURIST_SKIA_BACKEND STREQUAL "metal")
    target_sources(purist_graphics_skia PRIVATE
        include/purist/graphics/skia/SkiaMetalOverlay.h
        src/purist/graphics/skia/SkiaMetalOverlay.mm
    )
    target_compile_definitions(purist_graphics_skia PRIVATE PURIST_SKIA_METAL=1)
    # The CAMetalLayer presentation path (SkiaMetalOverlay.mm): Metal +
    # QuartzCore (CAMetalLayer, CACurrentMediaTime). Cocoa comes from
    # purist_graphics (PUBLIC). No -fobjc-arc anywhere: the overlay is MRC
    # (the explicit retain/release ledger mirrors libgamewindow's
    # platform/cocoa/renderer.mm).
    target_link_libraries(purist_graphics_skia PUBLIC
        "-framework Metal"
        "-framework QuartzCore"
    )
else()
    target_sources(purist_graphics_skia PRIVATE
        src/purist/graphics/skia/SkiaEGLOverlay.cpp
        src/purist/graphics/skia/SkiaEGLOverlay.h
    )
endif()

# Installing the library
install(TARGETS purist_graphics_skia DESTINATION lib-$<IF:$<CONFIG:Debug>,debug,release>)
install(DIRECTORY include/ DESTINATION include)
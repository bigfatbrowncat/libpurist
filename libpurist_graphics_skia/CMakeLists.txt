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
# primitives. (EGL/GLESv2 come from purist_graphics.)
target_link_libraries(purist_graphics_skia PUBLIC 
    purist_graphics
    ${SKIA_LINK_LIBS}
    z
    pthread
)

# The overlay implementations are selected per Skia backend:
#
#   - vulkan: only SkiaVulkanOverlay is built (headless Ganesh rendering +
#     per-frame dma-buf export). The Vulkan-enabled Skia libraries are built
#     with skia_use_gl=false / skia_use_egl=false, so there is no Skia GL
#     code to link SkiaEGLOverlay.cpp against — the GLES2 case of
#     createSkiaOverlay throws instead (PURIST_SKIA_VULKAN is defined for the
#     library's own sources, and the display backends key off it the same way).
#
#   - gles (default): only SkiaEGLOverlay is built (EGL/GLES2 through
#     GrGLMakeAssembledGLESInterface). The gles Skia libraries have no Vulkan
#     backend to drive, so SkiaVulkanOverlay is not built and the
#     GraphicsBackend::Vulkan case of createSkiaOverlay throws.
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
else()
    target_sources(purist_graphics_skia PRIVATE
        src/purist/graphics/skia/SkiaEGLOverlay.cpp
        src/purist/graphics/skia/SkiaEGLOverlay.h
    )
endif()

# Installing the library
install(TARGETS purist_graphics_skia DESTINATION lib-$<IF:$<CONFIG:Debug>,debug,release>)
install(DIRECTORY include/ DESTINATION include)
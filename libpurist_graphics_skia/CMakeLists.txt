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
    src/purist/graphics/skia/SkiaEGLOverlay.cpp
    src/purist/graphics/skia/SkiaEGLOverlay.h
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

# Installing the library
install(TARGETS purist_graphics_skia DESTINATION lib-$<IF:$<CONFIG:Debug>,debug,release>)
install(DIRECTORY include/ DESTINATION include)
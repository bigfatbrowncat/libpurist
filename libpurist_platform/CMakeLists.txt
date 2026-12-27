project(purist_platform)

add_library(purist_platform STATIC
    # Public includes
    include/purist/EventHandle.h
    include/purist/EventLoop.h
    include/purist/Platform.h
    include/purist/exceptions.h
    # The graphics enums held by the Platform object (they live here, not in
    # libpurist_graphics, because libpurist_graphics depends on
    # libpurist_platform — not the other way around).
    include/purist/graphics/Backend.h
    include/purist/graphics/DisplayPlatform.h

    # Private includes/sources
    src/purist/Platform.cpp
    src/purist/global_init.cpp
    src/purist/global_init.h
)

# Per-platform event loop: the poll()-based loop on Unix (Linux), the
# message-pump stub on Win32 and the run-loop stub on macOS.
if(WIN32)
    target_sources(purist_platform PRIVATE
        src/purist/platform/win32/EventLoopWin32.cpp
        src/purist/platform/win32/EventLoopWin32.h
    )
elseif(APPLE)
    target_sources(purist_platform PRIVATE
        src/purist/platform/macos/EventLoopMacOS.cpp
        src/purist/platform/macos/EventLoopMacOS.h
    )
else()
    target_sources(purist_platform PRIVATE
        src/purist/platform/linux/EventLoopPoll.cpp
        src/purist/platform/linux/EventLoopPoll.h
    )
endif()

# pkg-config is a Unix tool; the Win32 build has neither it nor any of the
# (commented-out) pkg_search_module results below to use, and the macOS
# build (Apple toolchain only) has no pkg-config — nor any use for it,
# since every pkg_search_module below is commented out.
if(NOT WIN32 AND NOT APPLE)
    find_package(PkgConfig REQUIRED)
endif()
# #pkg_search_module(EVDEV REQUIRED libevdev)
# pkg_search_module(DRM REQUIRED libdrm)
# pkg_search_module(GBM REQUIRED gbm)
# #pkg_search_module(XKB_COMMON REQUIRED xkbcommon)
# pkg_search_module(GLES2 REQUIRED glesv2)
# pkg_search_module(GLVND REQUIRED libglvnd)

target_compile_features(purist_platform PUBLIC cxx_std_17)
set_property(TARGET purist_platform PROPERTY POSITION_INDEPENDENT_CODE ON)

# ----------------------------------------------------------------------------
# Build-time display platform / graphics backend selection.
#
# The Platform object contains the display platform and the graphics backend
# purist runs on, chosen at build time (not passed by the application): by
# default per target platform — BareKMSDRM + GLES2 on Linux, WindowCocoa +
# Metal on macOS, WindowWin32 + D3D11 on Windows — overridable at configure
# time with
#   -DPURIST_DISPLAY_PLATFORM=<DisplayPlatform member>
#   -DPURIST_GRAPHICS_BACKEND=<GraphicsBackend member>
# The values reach Platform.cpp as the PURIST_DISPLAY_PLATFORM and
# PURIST_GRAPHICS_BACKEND compile definitions, naming the members of
# purist::graphics::DisplayPlatform and purist::graphics::GraphicsBackend.
# ----------------------------------------------------------------------------
if(WIN32)
    set(_purist_default_platform WindowWin32)
    set(_purist_default_backend D3D11)
elseif(APPLE)
    set(_purist_default_platform WindowCocoa)
    set(_purist_default_backend Metal)
else()
    set(_purist_default_platform BareKMSDRM)
    set(_purist_default_backend GLES2)
endif()

if(NOT PURIST_DISPLAY_PLATFORM)
    set(PURIST_DISPLAY_PLATFORM "${_purist_default_platform}" CACHE STRING
        "Display platform purist runs on (a purist::graphics::DisplayPlatform member).")
endif()
if(NOT PURIST_GRAPHICS_BACKEND)
    set(PURIST_GRAPHICS_BACKEND "${_purist_default_backend}" CACHE STRING
        "Graphics backend purist renders with (a purist::graphics::GraphicsBackend member).")
endif()
set_property(CACHE PURIST_DISPLAY_PLATFORM PROPERTY STRINGS
    BareKMSDRM WindowGTK4 WindowCocoa WindowWin32)
set_property(CACHE PURIST_GRAPHICS_BACKEND PROPERTY STRINGS
    Raster GLES2 Vulkan D3D11 Metal)

target_compile_definitions(purist_platform PRIVATE
    PURIST_DISPLAY_PLATFORM=${PURIST_DISPLAY_PLATFORM}
    PURIST_GRAPHICS_BACKEND=${PURIST_GRAPHICS_BACKEND})
# target_include_directories(purist_graphics PRIVATE ${DRM_INCLUDE_DIRS})
# target_include_directories(purist_graphics PRIVATE ${GBM_INCLUDE_DIRS})
# #target_include_directories(purist_graphics PRIVATE ${EVDEV_INCLUDE_DIRS})
# #target_include_directories(purist_graphics PRIVATE ${XKB_COMMON_INCLUDE_DIRS})
# target_include_directories(purist_graphics PUBLIC ${GLES2_INCLUDE_DIRS})

#target_include_directories(purist_graphics PUBLIC ${purist_third_party}/evdevw/include)
target_include_directories(purist_platform PUBLIC ${purist_platform_SOURCE_DIR}/include)

if(purist_prefix)
    target_link_directories(purist_platform PUBLIC ${purist_prefix}/lib/${CMAKE_SYSTEM_PROCESSOR}-linux-musl)
    target_link_directories(purist_platform PUBLIC ${purist_prefix}/lib)
endif()

target_link_libraries(purist_platform PUBLIC 
)

# Installing the library
install(TARGETS purist_platform DESTINATION lib-$<IF:$<CONFIG:Debug>,debug,release>)
install(DIRECTORY include/ DESTINATION include)

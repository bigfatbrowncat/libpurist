project(purist_input)

embed_resources(res_locale_en_US_UTF_8_Compose
    res/locale/en_US.UTF-8/Compose
)

add_library(purist_input STATIC
    ${res_locale_en_US_UTF_8_Compose}

    # Public includes
    include/purist/input/KeyboardHandler.h
    include/purist/input/InputProvider.h
)

# Per-platform keyboards provider: the evdev/xkbcommon implementation on
# Unix (Linux), stubs on Win32 and macOS.
if(WIN32)
    target_sources(purist_input PRIVATE
        src/purist/input/win32/KeyboardsWin32.cpp
    )
elseif(APPLE)
    target_sources(purist_input PRIVATE
        src/purist/input/macos/KeyboardsMacOS.cpp
    )
else()
    target_sources(purist_input PRIVATE
        src/purist/input/linux/EvdevKeyboard.cpp
        src/purist/input/linux/EvdevKeyboard.h
        src/purist/input/linux/Keyboards.cpp
        src/purist/input/linux/Keyboards.h
    )
endif()

# pkg-config is a Unix tool; the Win32 keyboard provider (KeyboardsWin32.cpp)
# is a stub with no external dependencies, as is the macOS one
# (KeyboardsMacOS.cpp) — and the macOS build (Apple toolchain only) has no
# pkg-config at all.
if(NOT WIN32 AND NOT APPLE)
    find_package(PkgConfig REQUIRED)
endif()

target_compile_features(purist_input PUBLIC cxx_std_17)
set_property(TARGET purist_input PROPERTY POSITION_INDEPENDENT_CODE ON)

# Publishing the include dir
target_include_directories(purist_input PUBLIC ${purist_input_SOURCE_DIR}/include)

# Using includes from libpurist_platform
target_include_directories(purist_input PUBLIC ${purist_platform_SOURCE_DIR}/include)

if(WIN32)
    # The Win32 keyboard provider is a stub — no evdev/xkbcommon to link.
elseif(APPLE)
    # The macOS keyboard provider is a stub too — no evdev/xkbcommon to
    # link (the Cocoa framework comes in through purist_graphics).
elseif(purist_prefix)
    target_include_directories(purist_input PRIVATE ${EVDEV_INCLUDE_DIRS})
    target_include_directories(purist_input PRIVATE ${XKB_COMMON_INCLUDE_DIRS})

    target_include_directories(purist_input PUBLIC ${purist_third_party}/evdevw/include)
    target_include_directories(purist_input PUBLIC ${purist_prefix}/include)

    target_link_directories(purist_input PUBLIC ${purist_prefix}/lib/${CMAKE_SYSTEM_PROCESSOR}-linux-musl)
    target_link_directories(purist_input PUBLIC ${purist_prefix}/lib)

    target_link_libraries(purist_input PUBLIC 
        evdev
        xkbcommon
    )
else()
    pkg_check_modules(XKB_COMMON REQUIRED xkbcommon)
    target_include_directories(purist_input PRIVATE ${XKB_COMMON_INCLUDE_DIRS})

    target_link_libraries(purist_input PUBLIC 
        ${XKB_COMMON_LIBRARIES}
    )
endif()

# Installing the library
install(TARGETS purist_input DESTINATION lib-$<IF:$<CONFIG:Debug>,debug,release>)
install(DIRECTORY include/ DESTINATION include)

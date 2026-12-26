# C++20: the vendored Skia (third-party/skia-world) headers require it
# (SkSpan uses concepts/requires clauses and std::remove_cvref_t).
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Globally adding libasan for debug builds (GCC/Clang flags — MSVC has no
# -fsanitize/-fno-omit-frame-pointer equivalents; the MSVC debug build runs
# unsanitized).
#add_compile_options($<$<CONFIG:DEBUG>:-fsanitize=address,undefined>)
if(NOT MSVC)
    add_compile_options($<$<CONFIG:DEBUG>:-fsanitize=undefined>)
    add_compile_options($<$<CONFIG:DEBUG>:-fsanitize-recover=all>)
    add_compile_options($<$<CONFIG:DEBUG>:-fno-omit-frame-pointer>)
    #add_link_options($<$<CONFIG:DEBUG>:-fsanitize=address,undefined>)
    add_link_options($<$<CONFIG:DEBUG>:-fsanitize=undefined>)
    add_link_options($<$<CONFIG:DEBUG>:-fsanitize-recover=all>)
    add_link_options($<$<CONFIG:DEBUG>:-fno-omit-frame-pointer>)
endif()

# Making strict build checks everywhere
#add_compile_options(-Wall -Wno-attributes -Werror)
#add_link_options(-v)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Disabling RTTI globally, because Skia is built without it (Skia's own gn
# build uses /GR- on Windows — the same setting).
if(MSVC)
    add_compile_options($<$<COMPILE_LANGUAGE:CXX>:/GR->)
else()
    add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-fno-rtti>)
endif()

# A clang-only attribute; MSVC skips it — Skia's SkAttributes.h falls back to
# an empty SK_TRIVIAL_ABI when it isn't predefined.
if(NOT MSVC)
    add_compile_definitions($<$<CONFIG:DEBUG>:-DSK_TRIVIAL_ABI=[[clang::trivial_abi]]>)
endif()

#add_compile_definitions(-DSK_DEBUG)

#set(LIB_DIR "lib-$<$<CONFIG:Debug>:debug>$<$<CONFIG:Release>:release>")

# Configure pkg-config for sysroot (only when cross-compiling against a sysroot)
if(CMAKE_SYSROOT)
    set(ENV{PKG_CONFIG_DIR} "")
    set(ENV{PKG_CONFIG_LIBDIR} "${CMAKE_SYSROOT}/usr/lib/pkgconfig:${CMAKE_SYSROOT}/usr/share/pkgconfig")
    set(ENV{PKG_CONFIG_SYSROOT_DIR} ${CMAKE_SYSROOT})
endif()

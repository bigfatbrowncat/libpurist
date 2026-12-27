cmake_minimum_required(VERSION 3.18)

include(globals.cmake)

project(purist)

# The WindowCocoa display backend (macOS) is an Objective-C++ source (.mm):
# enable the OBJCXX language on Apple hosts (the tetris root enables it the
# same way for its own build of this tree).
if(APPLE)
    enable_language(OBJCXX)
endif()

set(purist_third_party "${purist_SOURCE_DIR}/third-party")

# Optional prebuilt third-party prefix (mesa/libdrm/libevdev...).
# When set, its libraries are used; otherwise system libraries are used.
set(PURIST_THIRD_PARTY_PREFIX "" CACHE PATH
    "Path to a prebuilt third-party prefix. When empty, system libraries are used.")
set(purist_prefix "${PURIST_THIRD_PARTY_PREFIX}")

if(purist_prefix)
    set(CMAKE_PREFIX_PATH "${purist_prefix}")
endif()

include_directories(${purist_third_party}/embed-resource)
add_subdirectory(${purist_third_party}/embed-resource)

# ----------------------------------------------------------------------------
#  Skia — static libraries (third-party/skia-world), built in two stages:
#
#    configure — at CMake configure time (build.py configure): fetch the
#    build tools (gn/ninja), sync the submodules, apply the source patches,
#    `gn gen` the ninja build, and record the static-lib target lists in
#    the out dir. No compilation.
#    build     — at CMake build time (a custom command whose outputs are
#    the libraries themselves, running build.py build): ninja the static
#    libraries. The link lines reference the libraries as implicit inputs,
#    and a custom target that DEPENDS on them makes CMake emit the command's
#    edge — so ninja has a rule for every library the link lines mention and
#    builds them before linking. build.py build is incremental (ninja);
#    after changing the Skia sources or the GN args, delete the out dir (or
#    run build.py build directly) to force a rebuild.
#
# The skia submodule must be checked out (git submodule update --init in
# third-party/skia-world) before configuring.
#
# PURIST_SKIA_BACKEND: the GPU backend of the Skia build, defaulting to the
# host's build.py default (vulkan on Linux, angle-dx11 on Windows, metal on
# macOS); the other selectable values are the remaining backends of the same
# host (Linux: gles). build.py rejects a backend that doesn't target this
# host, and the out dir name mirrors build.py's out_rel_dir: the host default
# keeps the plain static-{debug,release} name, any other backend gets a
# -<backend> suffix.
# SKIA_OUT_DIR: the skia-world out dir holding the Skia libraries. Defaults
# to the repo's third-party/skia-world/out/static-{debug,release}(-<backend>);
# when an explicit SKIA_OUT_DIR is passed, it is never built and must already
# contain the libraries (they then serve every configuration), e.g.
#   -DSKIA_OUT_DIR=/path/to/skia-world/out/static-release-gles
#
# The link line (SKIA_LINK_LIBS) is generated at configure time, but the
# libraries themselves only exist after the build stage — so for the default
# out dirs the link list is derived from the configure stage's target list
# (lib_targets_nodupes.txt: one ninja target name per line, each a path
# relative to the out dir), not from a glob of the out dir. The same list is
# the custom command's OUTPUT, which is what gives ninja the rule (and the
# ordering) the link line's implicit inputs need.
# Single-config generators pick the dir via CMAKE_BUILD_TYPE (everything
# but debug maps to release). Multi-config generators (Visual Studio,
# Ninja Multi-Config) configure both dirs and select per configuration at
# generate time via generator expressions.
# ----------------------------------------------------------------------------
set(SKIA_ROOT "${purist_third_party}/skia-world/skia")
set(SKIA_WORLD_DIR "${purist_third_party}/skia-world")

# The host's build.py default backend (DEFAULT_BACKENDS in skia-world/build.py):
# the plain out dir name belongs to it, and build.py errors on a backend that
# doesn't target this host.
if(WIN32)
    set(_purist_skia_host_default "angle-dx11")
elseif(APPLE)
    set(_purist_skia_host_default "metal")
else()
    set(_purist_skia_host_default "vulkan")
endif()

set(PURIST_SKIA_BACKEND "${_purist_skia_host_default}" CACHE STRING
    "Skia GPU backend for the skia-world build (Linux: vulkan or gles; Windows: angle-dx11; macOS: metal).")
set_property(CACHE PURIST_SKIA_BACKEND PROPERTY STRINGS vulkan gles angle-dx11 metal)

if(NOT EXISTS "${SKIA_ROOT}/BUILD.gn")
    message(FATAL_ERROR
        "Skia checkout not found at ${SKIA_ROOT}. Run:\n"
        "    git submodule update --init --recursive  (in third-party/skia-world)")
endif()

# Collect the Skia static libraries in <dir> into <outvar>. Only used for an
# explicitly passed SKIA_OUT_DIR, which is prebuilt and may not be a
# skia-world out dir.
macro(_purist_glob_skia_libs _dir _outvar)
    if(WIN32)
        file(GLOB _purist_skia_libs "${_dir}/*.lib")
    else()
        file(GLOB _purist_skia_libs "${_dir}/lib*.a")
        # libpathkit.a is a standalone copy of the path-ops/path-measurement
        # objects that libskia.a already contains; linking it alongside
        # libskia.a fails with multiple definitions.
        list(REMOVE_ITEM _purist_skia_libs "${_dir}/libpathkit.a")
    endif()
    set(${_outvar} ${_purist_skia_libs})
endmacro()

# Derive the link libraries for one configured skia-world out dir from the
# target list its configure stage wrote (lib_targets_nodupes.txt — one ninja
# target name per line, each a path relative to the out dir). The libraries
# themselves are produced by the build stage, so they cannot be globbed at
# configure time; the list is the contract the build stage fulfils.
function(_purist_skia_libs_from_list _dir _outvar)
    set(_list "${_dir}/lib_targets_nodupes.txt")
    if(NOT EXISTS "${_list}")
        message(FATAL_ERROR
            "skia-world out dir ${_dir} is not configured (no "
            "lib_targets_nodupes.txt). Run: python3 "
            "${SKIA_WORLD_DIR}/build.py configure <config> "
            "--backend=${PURIST_SKIA_BACKEND}.")
    endif()
    file(STRINGS "${_list}" _purist_list_lines)
    set(_libs)
    foreach(_line IN LISTS _purist_list_lines)
        if(NOT _line)
            continue()
        endif()
        # Windows ninja may prefix target names with "./".
        string(REGEX REPLACE "^\\./" "" _line "${_line}")
        list(APPEND _libs "${_dir}/${_line}")
    endforeach()
    set(${_outvar} ${_libs} PARENT_SCOPE)
endfunction()

# The out dir build.py uses for one configuration + backend (mirrors
# build.py's out_rel_dir: the host's default backend keeps the plain name,
# any other backend gets a -<backend> suffix).
function(_purist_skia_out_dir _cfg _outvar)
    if(PURIST_SKIA_BACKEND STREQUAL _purist_skia_host_default)
        set(_dir "${SKIA_WORLD_DIR}/out/static-${_cfg}")
    else()
        set(_dir "${SKIA_WORLD_DIR}/out/static-${_cfg}-${PURIST_SKIA_BACKEND}")
    endif()
    set(${_outvar} "${_dir}" PARENT_SCOPE)
endfunction()

# Run build.py's configure stage for one configuration, if its out dir is
# not configured yet (the target list is the marker). CMake runs it at
# configure time; it is the cheap half (no compilation) and is skipped on
# reconfigures once the out dir is configured.
function(_purist_skia_configure _cfg)
    _purist_skia_out_dir(${_cfg} _out)
    if(EXISTS "${_out}/lib_targets_nodupes.txt")
        return()
    endif()
    message(STATUS "Configuring Skia (${_cfg}, backend=${PURIST_SKIA_BACKEND}) "
                   "with skia-world/build.py (fetch tools, sync deps, gn gen); "
                   "this takes a while")
    execute_process(
        COMMAND ${Python3_EXECUTABLE} -u
                ${SKIA_WORLD_DIR}/build.py configure ${_cfg}
                --backend=${PURIST_SKIA_BACKEND}
        RESULT_VARIABLE _purist_skia_configure_result)
    if(NOT _purist_skia_configure_result EQUAL 0)
        message(FATAL_ERROR
            "skia-world build.py configure ${_cfg} failed (exit code "
            "${_purist_skia_configure_result}); fix the cause in the output "
            "above and re-run CMake — build.py resumes incrementally.")
    endif()
    if(NOT EXISTS "${_out}/lib_targets_nodupes.txt")
        message(FATAL_ERROR
            "skia-world build.py configure ${_cfg} left no target list in "
            "${_out}.")
    endif()
endfunction()

# The circular dependencies between the Skia static libraries:
#   - GNU ld: --start-group/--end-group (the group is rescanned until closed).
#   - MSVC: takes the .lib paths as-is (link.exe resolves as needed).
#   - Apple ld64: no --start-group; the libraries are listed once.
macro(_purist_wrap_skia_link_libs _libs _outvar)
    if(MSVC OR APPLE)
        set(${_outvar} ${${_libs}})
    else()
        set(${_outvar} -Wl,--start-group ${${_libs}} -Wl,--end-group)
    endif()
endmacro()

find_package(Python3 REQUIRED COMPONENTS Interpreter)

if(DEFINED SKIA_OUT_DIR)
    # Explicitly passed out dir: its libraries serve every configuration
    # (the Debug and the release configs of the app both link them); CMake
    # never builds it, so the libraries must already exist.
    _purist_glob_skia_libs("${SKIA_OUT_DIR}" SKIA_LIBS)
    if(NOT SKIA_LIBS)
        message(FATAL_ERROR
            "No Skia static libraries in SKIA_OUT_DIR (${SKIA_OUT_DIR}). "
            "Build Skia with the third-party/skia-world build.py first.")
    endif()
    _purist_wrap_skia_link_libs(SKIA_LIBS SKIA_LINK_LIBS)

elseif(CMAKE_CONFIGURATION_TYPES)
    # Multi-config generator (Visual Studio, Ninja Multi-Config, ...):
    # CMAKE_BUILD_TYPE is empty or irrelevant at configure time, so both
    # configurations are configured here and selected per configuration at
    # generate time via generator expressions.
    foreach(_purist_cfg debug release)
        _purist_skia_configure(${_purist_cfg})
        _purist_skia_out_dir(${_purist_cfg} _purist_out)
        _purist_skia_libs_from_list("${_purist_out}" _purist_libs_${_purist_cfg})
        if(NOT _purist_libs_${_purist_cfg})
            message(FATAL_ERROR
                "No Skia static-lib targets recorded for ${_purist_cfg} in "
                "${_purist_out} (lib_targets_nodupes.txt is empty).")
        endif()
        # The build stage: ninja the static libraries of one configured
        # configuration. Declaring the libraries themselves as the command's
        # OUTPUT gives ninja the rule (and the ordering) the link lines'
        # implicit inputs need. The command runs whenever any of its outputs
        # is missing; build.py build is incremental (ninja), so a re-run is
        # a cheap check. After changing the Skia sources or the GN args,
        # delete the out dir (or run build.py build directly).
        add_custom_command(
            OUTPUT ${_purist_libs_${_purist_cfg}}
            COMMAND ${Python3_EXECUTABLE} -u
                    ${SKIA_WORLD_DIR}/build.py build ${_purist_cfg}
                    --backend=${PURIST_SKIA_BACKEND}
            COMMENT "[skia] building the skia-world static libraries (${_purist_cfg})"
            VERBATIM)
        # The target's only job: make CMake emit the custom command's edge.
        # The generator wires custom-command outputs into the build graph
        # only via target sources / target DEPENDS — a link line referencing
        # them is not enough, and ninja then fails at load time with
        # "missing and no known rule to make it". Nothing depends on the
        # target itself — the link edges' implicit inputs pull the libraries
        # in.
        add_custom_target(skia-world-${_purist_cfg}
            DEPENDS ${_purist_libs_${_purist_cfg}})
    endforeach()
    add_custom_target(skia-world
        DEPENDS skia-world-debug skia-world-release)

    # Per-configuration link lists, selected by generator expression. The
    # semicolons inside a genex must be escaped, or CMake would split the
    # genex itself into multiple (broken) link items.
    _purist_wrap_skia_link_libs(_purist_libs_debug _purist_link_debug)
    _purist_wrap_skia_link_libs(_purist_libs_release _purist_link_release)
    string(REPLACE ";" "\\;" _purist_link_debug "${_purist_link_debug}")
    string(REPLACE ";" "\\;" _purist_link_release "${_purist_link_release}")
    set(SKIA_LINK_LIBS
        "$<$<CONFIG:Debug>:${_purist_link_debug}>;$<$<NOT:$<CONFIG:Debug>>:${_purist_link_release}>")

else()
    # Single-config generator: CMAKE_BUILD_TYPE picks the out dir.
    string(TOLOWER "${CMAKE_BUILD_TYPE}" _purist_cfg)
    if(NOT _purist_cfg STREQUAL "debug")
        # Everything but debug maps to release.
        set(_purist_cfg release)
    endif()
    _purist_skia_out_dir(${_purist_cfg} SKIA_OUT_DIR)
    _purist_skia_configure(${_purist_cfg})
    _purist_skia_libs_from_list("${SKIA_OUT_DIR}" SKIA_LIBS)
    if(NOT SKIA_LIBS)
        message(FATAL_ERROR
            "No Skia static-lib targets recorded in ${SKIA_OUT_DIR} "
            "(lib_targets_nodupes.txt is empty).")
    endif()
    # The build stage: ninja the static libraries at build time. Declaring
    # the libraries themselves as the command's OUTPUT gives ninja the rule
    # (and the ordering) the link line's implicit inputs need. The command
    # runs whenever any of its outputs is missing; build.py build is
    # incremental (ninja), so a re-run is a cheap check. After changing the
    # Skia sources or the GN args, delete the out dir (or run build.py
    # directly).
    add_custom_command(
        OUTPUT ${SKIA_LIBS}
        COMMAND ${Python3_EXECUTABLE} -u
                ${SKIA_WORLD_DIR}/build.py build ${_purist_cfg}
                --backend=${PURIST_SKIA_BACKEND}
        COMMENT "[skia] building the skia-world static libraries (${_purist_cfg})"
        VERBATIM)
    # The target's only job: make CMake emit the custom command's edge (the
    # generator wires custom-command outputs into the build graph only via
    # target sources / target DEPENDS — a link line referencing them is not
    # enough, and ninja would fail at load time with "missing and no known
    # rule to make it"). Nothing depends on the target itself — the link
    # edge's implicit inputs pull the libraries in.
    add_custom_target(skia-world DEPENDS ${SKIA_LIBS})
    _purist_wrap_skia_link_libs(SKIA_LIBS SKIA_LINK_LIBS)
endif()

add_subdirectory(libpurist_platform)
add_subdirectory(libpurist_input)
add_subdirectory(libpurist_graphics)
add_subdirectory(libpurist_graphics_skia)

# The examples are Linux-oriented: blinking_screen renders through the
# EGL/GLES2 stack (Windows has no GLES2 headers to compile it against, and
# macOS has none at all), and text_input_skia's runtime path is untested off
# Linux. Neither is part of any platform's tetris build, so both are skipped
# on Windows/macOS for now.
if(NOT WIN32 AND NOT APPLE)
    add_subdirectory(examples/blinking_screen)
    add_subdirectory(examples/text_input_skia)
endif()

# term_skia needs the libvterm third-party library (clone
# https://github.com/neovim/libvterm into third-party/libvterm)
if(EXISTS "${purist_third_party}/libvterm/include/vterm.h")
    add_subdirectory(examples/term_skia)
else()
    message(STATUS
        "examples/term_skia skipped: third-party/libvterm not found "
        "(clone https://github.com/neovim/libvterm into it)")
endif()

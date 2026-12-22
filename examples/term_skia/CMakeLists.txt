embed_resources(HackNerdFontMono 
    fonts/DejaVuSansMono/DejaVuSansMono.ttf
    fonts/HackNerdFontMono/HackNerdFontMono-Regular.ttf
    fonts/HackNerdFontMono/HackNerdFontMono-Bold.ttf
    fonts/HackNerdFontMono/HackNerdFontMono-Italic.ttf
    fonts/HackNerdFontMono/HackNerdFontMono-BoldItalic.ttf
)

# libvterm (third-party/libvterm) is a plain C library with a Makefile-based
# build; compile its sources directly as a static library instead. The
# generated .inc files it includes are checked into the repo, so there is no
# perl step. Its headers publish through the target's include dir.
file(GLOB VTERM_SOURCES CONFIGURE_DEPENDS
    ${purist_third_party}/libvterm/src/*.c)
add_library(vterm STATIC ${VTERM_SOURCES})
target_include_directories(vterm PUBLIC ${purist_third_party}/libvterm/include)
set_target_properties(vterm PROPERTIES
    C_STANDARD 99
    C_STANDARD_REQUIRED ON
    POSITION_INDEPENDENT_CODE ON)
# Upstream C code compiled as part of this project: keep its warnings to
# itself.
target_compile_options(vterm PRIVATE -w)

add_executable(term_skia
    term_skia.cpp
    TermSubprocess.cpp
    TermSubprocess.h
    VTermWrapper.cpp
    VTermWrapper.h
    SkiaTermRenderer.cpp
    SkiaTermRenderer.h
    ${HackNerdFontMono}
)

# The Skia static libraries (skparagraph, skunicode_core, skunicode_icu, ...)
# come in through purist_graphics_skia's PUBLIC SKIA_LINK_LIBS.
target_link_libraries(term_skia PUBLIC 
    purist_platform
    purist_input
    purist_graphics_skia
    vterm
)

add_dependencies(term_skia 
    purist_platform
    purist_input
    purist_graphics_skia
    skia-world
)

add_subdirectory(app_examples)

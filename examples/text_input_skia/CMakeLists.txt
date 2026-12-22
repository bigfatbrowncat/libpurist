embed_resources(NotoSansFont 
    fonts/noto-sans/NotoSans-Regular.ttf
    fonts/noto-sans/NotoSansHebrew-Regular.ttf
)

add_executable(text_input_skia
    text_input_skia.cpp
    TextInput.cpp
    TextInput.h
    ${NotoSansFont}
)
# The Skia static libraries (skparagraph, skunicode_core, skunicode_icu,
# skshaper, ...) come in through purist_graphics_skia's PUBLIC SKIA_LINK_LIBS.
target_link_libraries(text_input_skia PUBLIC 
    purist_graphics_skia
    purist_platform
    purist_input
)

add_dependencies(text_input_skia 
    purist_platform
    purist_input
    purist_graphics_skia
    skia-world
)

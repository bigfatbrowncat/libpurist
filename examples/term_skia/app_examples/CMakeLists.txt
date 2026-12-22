embed_resources(NotoSansFont1 
    fonts/noto-sans1/NotoSans-Regular.ttf
#    fonts/noto-sans1/NotoSansHebrew-Regular.ttf
)

add_executable(apc_test
    apc_test.cpp
    ${NotoSansFont1}
)

# Skia headers: the sources include <include/core/...> and <include/ports/...>,
# which resolve against the skia-world checkout root (SKIA_ROOT, set up by the
# root CMakeLists' skia-world section).
target_include_directories(apc_test PUBLIC ${SKIA_ROOT})

# The Skia static libraries (SKIA_LINK_LIBS: the whole target list from the
# skia-world configure stage, wrapped in --start-group/--end-group on GNU ld).
# z: Skia is built with skia_use_system_zlib; pthread: Skia's thread
# primitives.
target_link_libraries(apc_test PUBLIC 
    ${SKIA_LINK_LIBS}
    z
    pthread
)

# Make sure the Skia static libraries are built before linking.
add_dependencies(apc_test skia-world)

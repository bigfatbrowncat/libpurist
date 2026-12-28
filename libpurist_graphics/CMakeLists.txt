project(purist_graphics)

add_library(purist_graphics STATIC
    # Public includes
    # (Backend.h and DisplayPlatform.h live in libpurist_platform: they are
    # held by the Platform object, which libpurist_graphics builds upon.)
    include/purist/graphics/Display.h
    include/purist/graphics/DisplayBackend.h
    include/purist/graphics/DisplayContentsHandler.h
    include/purist/graphics/FrameBuffer.h
    include/purist/graphics/Mode.h
    include/purist/graphics/RenderContext.h
    include/purist/graphics/TargetSurface.h
    include/purist/graphics/VisualProvider.h
)

# Per-platform display backend: the DRM/KMS (GBM + EGL/GLES2) implementation
# on Linux, the WindowWin32 display backend on Win32 and the WindowCocoa
# display backend (an NSWindow with a CAMetalLayer content view, presented
# directly by the Metal Skia overlay) on macOS.
if(WIN32)
    target_sources(purist_graphics PRIVATE
        src/purist/graphics/win32/WindowWin32.cpp
        src/purist/graphics/win32/WindowWin32.h
    )
elseif(APPLE)
    target_sources(purist_graphics PRIVATE
        src/purist/graphics/macos/WindowCocoa.h
        src/purist/graphics/macos/WindowCocoa.mm
    )
else()
    target_sources(purist_graphics PRIVATE
        src/purist/graphics/linux/Card.cpp
        src/purist/graphics/linux/Card.h
        src/purist/graphics/linux/DisplayImpl.cpp
        src/purist/graphics/linux/DisplayImpl.h
        src/purist/graphics/linux/Displays.cpp
        src/purist/graphics/linux/Displays.h
        src/purist/graphics/linux/DumbBufferTargetSurfaceImpl.cpp
        src/purist/graphics/linux/DumbBufferTargetSurfaceImpl.h
        src/purist/graphics/linux/EGLRenderContext.cpp
        src/purist/graphics/linux/EGLRenderContext.h
        src/purist/graphics/linux/EGLTargetSurfaceImpl.cpp
        src/purist/graphics/linux/EGLTargetSurfaceImpl.h
        src/purist/graphics/linux/DumbBufferMapping.cpp
        src/purist/graphics/linux/DumbBufferMapping.h
        src/purist/graphics/linux/FrameBufferImpl.cpp
        src/purist/graphics/linux/FrameBufferImpl.h
        src/purist/graphics/linux/ModeConnector.cpp
        src/purist/graphics/linux/ModeConnector.h
        src/purist/graphics/linux/ModeModeInfo.cpp
        src/purist/graphics/linux/ModeModeInfo.h
        src/purist/graphics/linux/ModeCrtc.cpp
        src/purist/graphics/linux/ModeCrtc.h
        src/purist/graphics/linux/ModeEncoder.cpp
        src/purist/graphics/linux/ModeEncoder.h
        src/purist/graphics/linux/ModeResources.cpp
        src/purist/graphics/linux/ModeResources.h
        src/purist/graphics/linux/TargetSurfaceBackface.h
    )
endif()

# The WindowGTK4 display backend (GTK4 + libadwaita + epoxy): compiled only
# for Linux system builds whose display platform is WindowGTK4 (a BareKMSDRM
# build has no window — it must not pull GTK4/Wayland/X11 in at all). The
# cross-built musl prefix (purist_prefix) has no GTK4 — there
# Card.cpp's createVisualProvider() throws for WindowGTK4 (PURIST_GRAPHICS_GTK4
# is not defined, so the backend is not referenced).
if(NOT purist_prefix AND NOT WIN32 AND NOT APPLE
   AND PURIST_DISPLAY_PLATFORM STREQUAL "WindowGTK4")
    target_sources(purist_graphics PRIVATE
        src/purist/graphics/linux/GTK4DisplayBackend.cpp
        src/purist/graphics/linux/GTK4DisplayBackend.h
    )
endif()

# pkg-config is a Unix tool; the Win32 build links the D3D11/DXGI/DComp system
# import libraries directly and the macOS build links the Cocoa/QuartzCore/
# Metal frameworks directly (see the WIN32/APPLE branches below).
if(NOT WIN32 AND NOT APPLE)
    find_package(PkgConfig REQUIRED)
endif()

target_compile_features(purist_graphics PUBLIC cxx_std_17)
set_property(TARGET purist_graphics PROPERTY POSITION_INDEPENDENT_CODE ON)

# Publishing the include dir
target_include_directories(purist_graphics PUBLIC ${purist_graphics_SOURCE_DIR}/include)

# Using includes from libpurist_platform
target_include_directories(purist_graphics PUBLIC ${purist_platform_SOURCE_DIR}/include)

if(WIN32)
    # Win32: no pkg-config — the WindowWin32 display backend links the
    # D3D11/DXGI/DComp system import libraries directly (mirroring
    # libgamewindow's WIN32 UI_LINK list).
    # purist/input: the KeyboardHandler type the backend forwards the
    # window's key events to.
    target_include_directories(purist_graphics PRIVATE ${purist_input_SOURCE_DIR}/include)
    target_link_libraries(purist_graphics PUBLIC
        d3d11
        dxgi
        dcomp
        d3dcompiler
        dxguid
        gdi32
        user32
        synchronization
    )
elseif(APPLE)
    # macOS: no pkg-config — the WindowCocoa display backend links the
    # Cocoa/QuartzCore/Metal system frameworks directly (mirroring
    # libgamewindow's APPLE UI_LINK list: Metal/QuartzCore is the CAMetalLayer
    # presentation path, Cocoa is the window + input).
    # purist/input: the KeyboardHandler type the backend forwards the
    # window's key events to.
    target_include_directories(purist_graphics PRIVATE ${purist_input_SOURCE_DIR}/include)
    target_link_libraries(purist_graphics PUBLIC
        "-framework Cocoa"
        "-framework QuartzCore"
        "-framework Metal"
    )
elseif(purist_prefix)
    target_include_directories(purist_graphics PRIVATE ${DRM_INCLUDE_DIRS})
    target_include_directories(purist_graphics PRIVATE ${GBM_INCLUDE_DIRS})
    target_include_directories(purist_graphics PUBLIC ${GLES2_INCLUDE_DIRS})

    target_include_directories(purist_graphics PUBLIC ${purist_prefix}/include)
    target_include_directories(purist_graphics PUBLIC ${purist_prefix}/include/libdrm)  # TODO Remove this when the third party components are ordered
    target_link_directories(purist_graphics PUBLIC ${purist_prefix}/lib/${CMAKE_SYSTEM_PROCESSOR}-linux-musl)
    target_link_directories(purist_graphics PUBLIC ${purist_prefix}/lib)

    target_link_options(purist_graphics PRIVATE "-Wl,-z,muldefs")

    target_link_libraries(purist_graphics PUBLIC 
        evdev
        xkbcommon

        z
        drm 

        pciaccess

        #$<LINK_LIBRARY:WHOLE_ARCHIVE,drm_intel>
        gbm 
        #GLdispatch  # from glvnd
        #GLESv2      # from glvnd

        #EGL_mesa

        #-Wl,-Bdynamic
        #$<LINK_LIBRARY:WHOLE_ARCHIVE,/home/il/projects/libpurist/third-party/prefix/lib/aarch64-linux-musl/libgallium_dri.so>
        #-Wl,-Bstatic

        ${purist_prefix}/lib/${CMAKE_SYSTEM_PROCESSOR}-linux-musl/libgallium_dri.a
        $<LINK_LIBRARY:WHOLE_ARCHIVE,${purist_prefix}/lib/${CMAKE_SYSTEM_PROCESSOR}-linux-musl/gbm/dri_gbm.a>

        #$<LINK_LIBRARY:WHOLE_ARCHIVE,/home/il/projects/libpurist/third-party/mesa-meson-build/src/mesa/libmesa.a>

        #$<LINK_LIBRARY:WHOLE_ARCHIVE,/home/il/projects/libpurist/third-party/mesa-meson-build/src/compiler/nir/libnir.a>
        #$<LINK_LIBRARY:WHOLE_ARCHIVE,/home/il/projects/libpurist/third-party/mesa-meson-build/src/compiler/libcompiler.a>
        #$<LINK_LIBRARY:WHOLE_ARCHIVE,/home/il/projects/libpurist/third-party/mesa-meson-build/src/compiler/glsl/libglsl.a>
        #$<LINK_LIBRARY:WHOLE_ARCHIVE,/home/il/projects/libpurist/third-party/mesa-meson-build/src/compiler/glsl/libglsl_util.a>
        #$<LINK_LIBRARY:WHOLE_ARCHIVE,/home/il/projects/libpurist/third-party/mesa-meson-build/src/gallium/auxiliary/pipe-loader/libpipe_loader_static.a>

        #$<LINK_LIBRARY:WHOLE_ARCHIVE,/home/il/projects/libpurist/third-party/mesa-meson-build/src/gallium/auxiliary/libgallium.a>
        #$<LINK_LIBRARY:WHOLE_ARCHIVE,/home/il/projects/libpurist/third-party/mesa-meson-build/src/mesa/glapi/shared-glapi/libglapi.a>
        #$<LINK_LIBRARY:WHOLE_ARCHIVE,/home/il/projects/libpurist/third-party/mesa-meson-build/src/gallium/frontends/dri/libdri.a>
        #$<LINK_LIBRARY:WHOLE_ARCHIVE,/home/il/projects/libpurist/third-party/mesa-meson-build/src/gallium/winsys/sw/kms-dri/libswkmsdri.a>
        #$<LINK_LIBRARY:WHOLE_ARCHIVE,EGL_mesa>

        EGL         # from glvnd
        #GLdispatch
        GLESv2

        SPIRV-Tools
        #$<LINK_LIBRARY:WHOLE_ARCHIVE,/home/il/projects/libpurist/third-party/prefix/lib/aarch64-linux-musl/gbm/dri_gbm.a>
        #/home/il/projects/libpurist/third-party/prefix/lib/aarch64-linux-musl/gbm/dri_gbm.a
        
        -Wl,--allow-multiple-definition
        #-Wl,-u,gbmint_get_backend
        
        
        #/home/il/projects/libpurist/third-party/prefix/lib/aarch64-linux-musl/libgallium.a
        
        LLVMCore
        LLVMSupport
        LLVMAArch64Desc
        LLVMX86Desc
        LLVMMC
        LLVMTargetParser
        LLVMAArch64Utils
        LLVMRuntimeDyld
        LLVMObject
        LLVMBitReader
        LLVMTextAPI
        LLVMBinaryFormat
        LLVMDemangle
        LLVMTarget
        LLVMRemarks
        LLVMMCJIT
        LLVMAArch64CodeGen
        LLVMX86CodeGen
        LLVMCodeGen
        LLVMAnalysis
        LLVMTransformUtils
        LLVMProfileData
        LLVMGlobalISel
        LLVMDebugInfoDWARF
        LLVMCodeGenTypes
        LLVMAsmPrinter
        LLVMDebugInfoCodeView
        LLVMDebugInfoDWARFLowLevel
        LLVMCGData
        LLVMMCParser
        LLVMScalarOpts
        LLVMSelectionDAG
        LLVMExecutionEngine
        LLVMAArch64Info
        LLVMX86Info
        LLVMPasses
        LLVMInstrumentation
        LLVMipo
        LLVMLinker
        LLVMVectorize
        LLVMSandboxIR
        LLVMORCObject
        LLVMIRPrinter
        LLVMFrontendAtomic
        LLVMCoroutines
        LLVMHipStdPar
        LLVMObjCARCOpts
        LLVMCFGuard
        LLVMBitstreamReader
        LLVMDisassembler
        LLVMBitWriter
        LLVMIRReader
        LLVMMCDisassembler
        LLVMInstCombine
        LLVMFrontendOffloading
        LLVMObjectYAML
        LLVMAsmParser
    )
else()
    # System libraries
    pkg_check_modules(DRM REQUIRED libdrm)
    pkg_check_modules(GBM REQUIRED gbm)
    pkg_check_modules(GLES2 REQUIRED glesv2)
    pkg_check_modules(EGL REQUIRED egl)
    pkg_check_modules(XKB_COMMON REQUIRED xkbcommon)
    pkg_check_modules(PCIACCESS REQUIRED pciaccess)

    target_include_directories(purist_graphics PRIVATE ${DRM_INCLUDE_DIRS})
    target_include_directories(purist_graphics PRIVATE ${GBM_INCLUDE_DIRS})
    target_include_directories(purist_graphics PUBLIC ${GLES2_INCLUDE_DIRS})

    target_link_libraries(purist_graphics PUBLIC 
        z
        ${DRM_LIBRARIES}
        ${PCIACCESS_LIBRARIES}
        ${GBM_LIBRARIES}
        ${EGL_LIBRARIES}
        ${GLES2_LIBRARIES}
        ${XKB_COMMON_LIBRARIES}
    )

    # The WindowGTK4 display backend's dependencies (system WindowGTK4 builds
    # only — the cross-built musl prefix has no GTK4/libadwaita/epoxy, and a
    # BareKMSDRM build has no window, matching the conditional
    # GTK4DisplayBackend sources above).
    if(NOT purist_prefix AND NOT WIN32 AND NOT APPLE
       AND PURIST_DISPLAY_PLATFORM STREQUAL "WindowGTK4")
        pkg_check_modules(GTK4 REQUIRED IMPORTED_TARGET gtk4)
        pkg_check_modules(ADWAITA REQUIRED IMPORTED_TARGET libadwaita-1)
        pkg_check_modules(EPOXY REQUIRED IMPORTED_TARGET epoxy)

        # purist/input: the KeyboardHandler type the backend forwards the
        # window's key events to.
        target_include_directories(purist_graphics PRIVATE ${purist_input_SOURCE_DIR}/include)
        target_compile_definitions(purist_graphics PRIVATE PURIST_GRAPHICS_GTK4=1)
        target_link_libraries(purist_graphics PRIVATE PkgConfig::GTK4 PkgConfig::ADWAITA PkgConfig::EPOXY)
    endif()
endif()

# Installing the library
install(TARGETS purist_graphics DESTINATION lib-$<IF:$<CONFIG:Debug>,debug,release>)
install(DIRECTORY include/ DESTINATION include)

cmake_minimum_required(VERSION 3.25)

project(MonadoPC LANGUAGES C CXX)

if (ANDROID)
    include(cmake/Android.cmake)
endif ()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(MONADO_ENABLE_AURORA "Build with Aurora GX/SDL3 backend" ON)
set(MONADO_REGION "US" CACHE STRING "Target Wii disc region (US, EU, JP)")
set_property(CACHE MONADO_REGION PROPERTY STRINGS US EU JP)

include(cmake/files.cmake)

# Common interface target for all MonadoPC game & middleware libraries
add_library(monado_common INTERFACE)

target_compile_definitions(monado_common INTERFACE
    NONMATCHING=1
    TARGET_PC=1
    VERSION_${MONADO_REGION}=1
)

target_include_directories(monado_common INTERFACE
    ${CMAKE_SOURCE_DIR}/include/monado_platform
    ${CMAKE_SOURCE_DIR}/include
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/libs/monolib/include
    ${CMAKE_SOURCE_DIR}/libs/nw4r/include
    ${CMAKE_SOURCE_DIR}/libs/CriWare/include
    ${CMAKE_SOURCE_DIR}/libs/CriWare/include/criware
    ${CMAKE_SOURCE_DIR}/libs/RVL_SDK/include
    ${CMAKE_SOURCE_DIR}/libs/NdevExi2A/include
)

if (MSVC)
    target_compile_options(monado_common INTERFACE
        /fp:precise
        /wd4068 # unknown pragma
        /wd4100 # unreferenced formal parameter
        /wd4244 # narrowing conversion
        /wd4267 # size_t conversion
        /wd4996 # deprecated POSIX/CRT names
    )
else ()
    target_compile_options(monado_common INTERFACE
        -fno-strict-aliasing
        -fno-delete-null-pointer-checks
        -fwrapv
        -ffp-contract=off
        -Wno-unknown-pragmas
        -Wno-multichar
        -Wno-deprecated-declarations
        -Wno-unused-parameter
        -Wno-unused-variable
        -Wno-unused-function
        -Wno-sign-compare
        -Wno-switch
        -Wno-reorder
        -Wno-delete-non-virtual-dtor
        -Wno-invalid-offsetof
        -Wno-nonportable-include-path
    )
endif ()

# ---------------------------------------------------------------------------
# Subsystem libraries
# ---------------------------------------------------------------------------

add_library(monado_nw4r OBJECT ${MONADO_NW4R_SOURCES})
target_link_libraries(monado_nw4r PRIVATE monado_common)

add_library(monado_monolib OBJECT ${MONADO_MONOLIB_SOURCES})
target_link_libraries(monado_monolib PRIVATE monado_common)

add_library(monado_criware OBJECT ${MONADO_CRIWARE_SOURCES})
target_link_libraries(monado_criware PRIVATE monado_common)
target_include_directories(monado_criware PRIVATE
    ${CMAKE_SOURCE_DIR}/libs/CriWare/src/adx/adxf
    ${CMAKE_SOURCE_DIR}/libs/CriWare/src/adx/adxt
    ${CMAKE_SOURCE_DIR}/libs/CriWare/src/adx/adxt/srcwii
    ${CMAKE_SOURCE_DIR}/libs/CriWare/src/adx/ahx
    ${CMAKE_SOURCE_DIR}/libs/CriWare/src/adx/cricfg
    ${CMAKE_SOURCE_DIR}/libs/CriWare/src/adx/cvfs
    ${CMAKE_SOURCE_DIR}/libs/CriWare/src/adx/gcci
    ${CMAKE_SOURCE_DIR}/libs/CriWare/src/adx/lsc
    ${CMAKE_SOURCE_DIR}/libs/CriWare/src/adx/mfci
    ${CMAKE_SOURCE_DIR}/libs/CriWare/src/adx/sj
    ${CMAKE_SOURCE_DIR}/libs/CriWare/src/adx/std
    ${CMAKE_SOURCE_DIR}/libs/CriWare/src/adx/svm
    ${CMAKE_SOURCE_DIR}/libs/CriWare/src/adx/wiirna
    ${CMAKE_SOURCE_DIR}/libs/CriWare/src/sofdec/cft
    ${CMAKE_SOURCE_DIR}/libs/CriWare/src/sofdec/cft/srcgc
    ${CMAKE_SOURCE_DIR}/libs/CriWare/src/sofdec/mwply
    ${CMAKE_SOURCE_DIR}/libs/CriWare/src/sofdec/sfdcore/dct
    ${CMAKE_SOURCE_DIR}/libs/CriWare/src/sofdec/sfdcore/memcpy
    ${CMAKE_SOURCE_DIR}/libs/CriWare/src/sofdec/sfdcore/mps
    ${CMAKE_SOURCE_DIR}/libs/CriWare/src/sofdec/sfdcore/mpv
    ${CMAKE_SOURCE_DIR}/libs/CriWare/src/sofdec/sfdcore/sfd
    ${CMAKE_SOURCE_DIR}/libs/CriWare/src/sofdec/sfdcore/sfh
    ${CMAKE_SOURCE_DIR}/libs/CriWare/src/sofdec/sfdcore/uty
    ${CMAKE_SOURCE_DIR}/libs/CriWare/src/sofdec/sfx
    ${CMAKE_SOURCE_DIR}/libs/CriWare/src/sofdec/sud
)

add_library(monado_kyoshin OBJECT ${MONADO_KYOSHIN_SOURCES})
target_link_libraries(monado_kyoshin PRIVATE monado_common)

# Aggregate target for Milestone 0 compile verification across all 4 subsystems
add_custom_target(monado_compile_all
    DEPENDS monado_nw4r monado_monolib monado_criware monado_kyoshin
)

# ---------------------------------------------------------------------------
# MonadoPC platform shims (Milestone 2: headless runtime + boot executable)
# ---------------------------------------------------------------------------
set(MONADO_PLATFORM_COMMON_SOURCES
    src/monado/os/arena.cpp
    src/monado/os/alarm.cpp
    src/monado/os/cache.cpp
    src/monado/os/font.cpp
    src/monado/os/interrupt.cpp
    src/monado/os/message.cpp
    src/monado/os/mutex.cpp
    src/monado/os/report.cpp
    src/monado/os/system.cpp
    src/monado/os/thread.cpp
    src/monado/os/time.cpp
    src/monado/mem/frame_heap.cpp
    src/monado/config/config.cpp
    src/monado/fs/arc.cpp
    src/monado/fs/disc_nod.cpp
    src/monado/fs/dvd.cpp
    src/monado/fs/nand.cpp
    src/monado/sys/cx.cpp
    src/monado/sys/enc.cpp
    src/monado/sys/hbm.cpp
    src/monado/sys/sc.cpp
    src/monado/sys/tpl.cpp
    src/monado/mtx/mtx.cpp
    src/monado/mtx/vec_quat.cpp
)

# What the graphics backends share
set(MONADO_GFX_COMMON_SOURCES
    src/monado/gfx_common/gx_render_modes.cpp
    src/monado/gfx_common/gx_tex_obj.cpp
    src/monado/gfx_common/vi_settings.cpp
)

# Software AX DSP audio mixer shared by both targets (output backend chosen per target)
set(MONADO_AUDIO_COMMON_SOURCES
    src/monado/audio/ax_voice.cpp
    src/monado/audio/ax_mixer.cpp
    src/monado/audio/ax_driver.cpp
    src/monado/audio/mix_sdk.cpp
    src/monado/audio/wenc_sdk.cpp
    src/monado/audio/axfx_sdk.cpp
    src/monado/audio/axfx_extra.cpp
)

set(MONADO_HEADLESS_BACKEND_SOURCES
    ${MONADO_GFX_COMMON_SOURCES}
    ${MONADO_AUDIO_COMMON_SOURCES}
    src/monado/audio/output_null.cpp
    src/monado/gfx_headless/gx_headless.cpp
    src/monado/gfx_headless/vi_headless.cpp
    src/monado/input_headless/pad_headless.cpp
)

find_package(Threads REQUIRED)

add_executable(MonadoPC_headless
    $<TARGET_OBJECTS:monado_kyoshin>
    $<TARGET_OBJECTS:monado_monolib>
    $<TARGET_OBJECTS:monado_nw4r>
    $<TARGET_OBJECTS:monado_criware>
    ${MONADO_PLATFORM_COMMON_SOURCES}
    ${MONADO_HEADLESS_BACKEND_SOURCES}
)
target_link_libraries(MonadoPC_headless PRIVATE monado_common Threads::Threads)

# ---------------------------------------------------------------------------
# Aurora (GX / WebGPU / SDL3 / DVD / WPAD / KPAD)
# ---------------------------------------------------------------------------
if (MONADO_ENABLE_AURORA)
    set(AURORA_RVL ON CACHE BOOL "" FORCE)
    set(AURORA_ENABLE_GX ON CACHE BOOL "" FORCE)
    set(AURORA_ENABLE_DVD ON CACHE BOOL "" FORCE)
    set(AURORA_ENABLE_CARD OFF CACHE BOOL "" FORCE)
    set(AURORA_ENABLE_THP OFF CACHE BOOL "" FORCE)
    set(AURORA_ENABLE_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(AURORA_ENABLE_TESTS OFF CACHE BOOL "" FORCE)
    add_subdirectory(extern/aurora EXCLUDE_FROM_ALL)

    # The only sources that see Aurora's headers. Those declare the same names as
    # libs/RVL_SDK, down to file names that differ only in case, so the two sets
    # of include directories must not meet in one target.
    add_library(monado_aurora_host OBJECT
        src/monado/main_aurora.cpp
        src/monado/audio/output_sdl3.cpp
        src/monado/gfx_aurora/aurora_host.cpp
        src/monado/gfx_aurora/input_aurora.cpp
        src/monado/gfx_aurora/screenshot.cpp
        src/monado/ui/monado_ui.cpp
    )
    set_target_properties(monado_aurora_host PROPERTIES CXX_STANDARD 20)
    # Not aurora::os, aurora::dvd and aurora::mtx: src/monado has its own
    target_link_libraries(monado_aurora_host PRIVATE
        aurora::main
        aurora::kpad
        aurora::wpad
        aurora::pad
        aurora::gx
        aurora::vi
        aurora::core
    )

    # The windowed game. It has its own build of the game's main().
    add_executable(MonadoPC
        "$<FILTER:$<TARGET_OBJECTS:monado_kyoshin>,EXCLUDE,/kyoshin/main\\.cpp\\.>"
        src/kyoshin/main.cpp
        $<TARGET_OBJECTS:monado_monolib>
        $<TARGET_OBJECTS:monado_nw4r>
        $<TARGET_OBJECTS:monado_criware>
        ${MONADO_PLATFORM_COMMON_SOURCES}
        ${MONADO_GFX_COMMON_SOURCES}
        ${MONADO_AUDIO_COMMON_SOURCES}
        src/monado/gfx_aurora/aurora_abi_rvl.cpp
        src/monado/gfx_aurora/gx_aurora_bridge.cpp
        src/monado/gfx_aurora/kpad_aurora_bridge.cpp
        src/monado/gfx_aurora/vi_aurora.cpp
    )
    target_compile_definitions(MonadoPC PRIVATE MONADO_USE_AURORA_MAIN=1)
    target_link_libraries(MonadoPC PRIVATE
        monado_common monado_aurora_host Threads::Threads)

    # nod reads disc images (src/monado/fs/disc_nod.cpp). Aurora finds the prebuilt package in
    # its own directory scope, where the imported target stays: find it again for this one.
    if (NOT TARGET nod::nod)
        set(_monado_saved_bsl "${BUILD_SHARED_LIBS}")
        if (AURORA_NOD_LINKAGE STREQUAL "static")
            set(BUILD_SHARED_LIBS OFF)
        else ()
            set(BUILD_SHARED_LIBS ON)
        endif ()
        find_package(nod CONFIG QUIET)
        set(BUILD_SHARED_LIBS "${_monado_saved_bsl}")
        unset(_monado_saved_bsl)
    endif ()
    if (TARGET nod::nod)
        target_compile_definitions(MonadoPC PRIVATE MONADO_HAS_NOD=1)
        target_link_libraries(MonadoPC PRIVATE nod::nod)
    else ()
        message(WARNING "nod not found: MonadoPC will not read disc images")
    endif ()
endif ()

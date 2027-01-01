cmake_minimum_required(VERSION 3.25)

project(ReplicaMonado LANGUAGES C CXX)

if (ANDROID)
    include(cmake/Android.cmake)
endif ()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Xcode 16.x (used on GitHub's macos-15 runner) gates std::jthread / std::stop_token
# (needed by extern/aurora/lib/thread.hpp) behind -fexperimental-library.
if (APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "AppleClang")
    add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-fexperimental-library>)
    add_link_options(-fexperimental-library)
endif ()

# Before all targets, as it is for all of them
include(cmake/KeepDestructorStores.cmake)

# ---------------------------------------------------------------------------
# Version: the file VERSION, unless a release build passes its tag as -DMONADO_VERSION=X.Y.Z
# ---------------------------------------------------------------------------
set(MONADO_VERSION "" CACHE STRING "Version of this build. Empty: from the file VERSION")
set(MONADO_VERSION_STRING "${MONADO_VERSION}")
if (MONADO_VERSION_STRING STREQUAL "")
    file(READ "${CMAKE_SOURCE_DIR}/VERSION" MONADO_VERSION_STRING)
    string(STRIP "${MONADO_VERSION_STRING}" MONADO_VERSION_STRING)
endif ()
if (NOT MONADO_VERSION_STRING MATCHES "^(0|[1-9][0-9]*)\\.(0|[1-9][0-9]*)\\.(0|[1-9][0-9]*)(-[0-9A-Za-z-]+(\\.[0-9A-Za-z-]+)*)?$")
    message(FATAL_ERROR "'${MONADO_VERSION_STRING}' is not a version like 1.2.3 or 1.2.3-rc1")
endif ()
set(MONADO_VERSION_MAJOR "${CMAKE_MATCH_1}")
set(MONADO_VERSION_MINOR "${CMAKE_MATCH_2}")
set(MONADO_VERSION_PATCH "${CMAKE_MATCH_3}")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/VERSION")

# The commit, which source archives do not have
set(MONADO_GIT_HASH "unknown")
find_package(Git QUIET)
if (GIT_FOUND)
    execute_process(
        COMMAND "${GIT_EXECUTABLE}" rev-parse --short=7 HEAD
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        OUTPUT_VARIABLE _monado_git_hash OUTPUT_STRIP_TRAILING_WHITESPACE
        RESULT_VARIABLE _monado_git_result ERROR_QUIET)
    if (_monado_git_result EQUAL 0)
        set(MONADO_GIT_HASH "${_monado_git_hash}")
        # Changes with every commit and checkout, so that the hash does not get old
        execute_process(
            COMMAND "${GIT_EXECUTABLE}" rev-parse --git-path logs/HEAD
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
            OUTPUT_VARIABLE _monado_git_log OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
        get_filename_component(_monado_git_log "${_monado_git_log}" ABSOLUTE
            BASE_DIR "${CMAKE_SOURCE_DIR}")
        if (EXISTS "${_monado_git_log}")
            set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_monado_git_log}")
        endif ()
    endif ()
endif ()

set(MONADO_GENERATED_DIR "${CMAKE_BINARY_DIR}/generated")
configure_file(cmake/version.h.in "${MONADO_GENERATED_DIR}/monado_version.h" @ONLY)
message(STATUS "ReplicaMonado ${MONADO_VERSION_STRING} (${MONADO_GIT_HASH})")

option(MONADO_ENABLE_AURORA "Build with Aurora GX/SDL3 backend" ON)
set(MONADO_REGION "US" CACHE STRING "Target Wii disc region (US, EU, JP)")
set_property(CACHE MONADO_REGION PROPERTY STRINGS US EU JP)
option(MONADO_BUILD_TESTS "Build asset-free unit tests" ON)

include(cmake/files.cmake)

# Common interface target for all ReplicaMonado game & middleware libraries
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
    ${MONADO_GENERATED_DIR}
    ${CMAKE_SOURCE_DIR}/libs/monolib/include
    ${CMAKE_SOURCE_DIR}/libs/nw4r/include
    ${CMAKE_SOURCE_DIR}/libs/CriWare/include
    ${CMAKE_SOURCE_DIR}/libs/CriWare/include/criware
    ${CMAKE_SOURCE_DIR}/libs/RVL_SDK/include
    ${CMAKE_SOURCE_DIR}/libs/NdevExi2A/include
)

# The game includes some files as "libs/...". The root is only for includes in quotes: where file
# names ignore case, <version> of the standard library would otherwise find the file VERSION.
if (MSVC AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    target_compile_options(monado_common INTERFACE "/clang:-iquote${CMAKE_SOURCE_DIR}")
elseif (MSVC)
    # Has no such option. Neither the game nor, as far as known, its library includes <version>.
    target_include_directories(monado_common INTERFACE ${CMAKE_SOURCE_DIR})
else ()
    target_compile_options(monado_common INTERFACE "-iquote${CMAKE_SOURCE_DIR}")
endif ()

if (WIN32 OR MSVC)
    target_compile_definitions(monado_common INTERFACE
        _USE_MATH_DEFINES=1
        NOMINMAX
    )
endif ()

if (MSVC)
    target_compile_options(monado_common INTERFACE
        /fp:precise
        /wd4068 # unknown pragma
        /wd4100 # unreferenced formal parameter
        /wd4244 # narrowing conversion
        /wd4267 # size_t conversion
        /wd4996 # deprecated POSIX/CRT names
    )
    # CMake's /EHsc says that extern "C" functions never throw, but OSExitThread and others end a thread
    # that way (src/monado/os/thread.cpp): the functions that call them would skip their destructors.
    target_compile_options(monado_common INTERFACE
        $<$<COMPILE_LANGUAGE:CXX>:/EHs>
        $<$<COMPILE_LANGUAGE:CXX>:/EHc->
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

# The model of the friendly slime, as an array in a source file. See assets/arachnophobia/README.md.
set(MONADO_SLIME_MODEL_FILE ${CMAKE_CURRENT_SOURCE_DIR}/assets/arachnophobia/friendly_slime.brres)
set(MONADO_SLIME_MODEL_SOURCE ${MONADO_GENERATED_DIR}/friendly_slime_model.cpp)
add_custom_command(
    OUTPUT ${MONADO_SLIME_MODEL_SOURCE}
    COMMAND ${CMAKE_COMMAND}
        -DMODEL_FILE=${MONADO_SLIME_MODEL_FILE}
        -DHEADER=${CMAKE_CURRENT_SOURCE_DIR}/libs/monolib/src/scn/SlimeRig.hpp
        -DOUTPUT=${MONADO_SLIME_MODEL_SOURCE}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_slime_model.cmake
    DEPENDS ${MONADO_SLIME_MODEL_FILE} cmake/embed_slime_model.cmake
    VERBATIM)

add_custom_target(monado_slime_model_source DEPENDS ${MONADO_SLIME_MODEL_SOURCE})

add_library(monado_monolib OBJECT ${MONADO_MONOLIB_SOURCES} ${MONADO_SLIME_MODEL_SOURCE})
add_dependencies(monado_monolib monado_slime_model_source)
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
# ReplicaMonado platform shims (Milestone 2: headless runtime + boot executable)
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
    src/monado/config/graphics_presets.cpp
    src/monado/config/shared_settings.cpp
    src/monado/profiles/profiles.cpp
    src/monado/save/enhanced_save.cpp
    src/monado/transmog/transmog.cpp
    src/monado/gambits/gambits.cpp
    src/monado/loadouts/loadouts.cpp
    src/monado/timings/timings.cpp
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

add_executable(ReplicaMonado_headless
    $<TARGET_OBJECTS:monado_kyoshin>
    $<TARGET_OBJECTS:monado_monolib>
    $<TARGET_OBJECTS:monado_nw4r>
    $<TARGET_OBJECTS:monado_criware>
    ${MONADO_PLATFORM_COMMON_SOURCES}
    ${MONADO_HEADLESS_BACKEND_SOURCES}
)
target_link_libraries(ReplicaMonado_headless PRIVATE monado_common Threads::Threads)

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

    # The pictures of buttons, as arrays in a source file.
    file(GLOB MONADO_BUTTON_PROMPTS CONFIGURE_DEPENDS assets/button_prompts/*/*.png)
    set(MONADO_BUTTON_PROMPTS_SOURCE ${MONADO_GENERATED_DIR}/button_prompt_pictures.cpp)
    # Changes when a picture is added or taken away, which the times of the others do not show
    set(MONADO_BUTTON_PROMPTS_LIST ${MONADO_GENERATED_DIR}/button_prompt_pictures.txt)
    file(CONFIGURE OUTPUT ${MONADO_BUTTON_PROMPTS_LIST} CONTENT "${MONADO_BUTTON_PROMPTS}" @ONLY)
    add_custom_command(
        OUTPUT ${MONADO_BUTTON_PROMPTS_SOURCE}
        COMMAND ${CMAKE_COMMAND} -DDIRECTORY=${CMAKE_CURRENT_SOURCE_DIR}/assets/button_prompts
            -DOUTPUT=${MONADO_BUTTON_PROMPTS_SOURCE}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_button_prompts.cmake
        DEPENDS ${MONADO_BUTTON_PROMPTS} ${MONADO_BUTTON_PROMPTS_LIST} cmake/embed_button_prompts.cmake
        VERBATIM)

    # Embedded TeX Gyre Heros font for the settings UI (matches the HD UI font).
    set(MONADO_UI_FONT_FILE ${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/texgyreheros-regular.otf)
    set(MONADO_UI_FONT_SOURCE ${MONADO_GENERATED_DIR}/ui_font_data.cpp)
    add_custom_command(
        OUTPUT ${MONADO_UI_FONT_SOURCE}
        COMMAND ${CMAKE_COMMAND}
            -DFONT_FILE=${MONADO_UI_FONT_FILE}
            -DHEADER=${CMAKE_CURRENT_SOURCE_DIR}/src/monado/ui/ui_font.hpp
            -DOUTPUT=${MONADO_UI_FONT_SOURCE}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_ui_font.cmake
        DEPENDS ${MONADO_UI_FONT_FILE} cmake/embed_ui_font.cmake
        VERBATIM)

    # What writes videos: src/monado/recording/encoder.hpp
    if (APPLE)
        # Both: with only OBJCXX the .m files of SDL would be compiled as Objective-C++ when it is built from source
        enable_language(OBJC)
        enable_language(OBJCXX)
        set(MONADO_VIDEO_ENCODER src/monado/recording/encoder_apple.mm)
        set_source_files_properties(${MONADO_VIDEO_ENCODER} PROPERTIES COMPILE_OPTIONS -fobjc-arc)
    else ()
        set(MONADO_VIDEO_ENCODER src/monado/recording/encoder_none.cpp)
    endif ()

    # The only sources that see Aurora's headers. Those declare the same names as
    # libs/RVL_SDK, down to file names that differ only in case, so the two sets
    # of include directories must not meet in one target.
    add_library(monado_aurora_host OBJECT
        src/monado/main_aurora.cpp
        src/monado/audio/output_sdl3.cpp
        src/monado/gfx_aurora/ambient_occlusion.cpp
        src/monado/gfx_aurora/painted_distance.cpp
        src/monado/gfx_aurora/soft_picture.cpp
        src/monado/gfx_aurora/aurora_host.cpp
        src/monado/gfx_aurora/button_prompts.cpp
        ${MONADO_BUTTON_PROMPTS_SOURCE}
        src/monado/gfx_aurora/character_shadows.cpp
        src/monado/gfx_aurora/fxaa.cpp
        src/monado/gfx_aurora/input_aurora.cpp
        src/monado/gfx_aurora/scenery_lamps.cpp
        src/monado/gfx_aurora/metal_reflections.cpp
        src/monado/gfx_aurora/blur_chain.cpp
        src/monado/gfx_aurora/energy_lines.cpp
        src/monado/gfx_aurora/scenery_shadows.cpp
        src/monado/gfx_aurora/water.cpp
        src/monado/gfx_aurora/screenshot.cpp
        src/monado/gfx_aurora/picture_finish.cpp
        src/monado/gfx_aurora/plant_marks.cpp
        src/monado/gfx_aurora/smaa.cpp
        src/monado/gfx_aurora/ui_assets.cpp
        src/monado/gfx_aurora/video_capture.cpp
        src/monado/recording/recorder.cpp
        ${MONADO_VIDEO_ENCODER}
        src/monado/test_rpc/test_rpc.cpp
        src/monado/ui/monado_ui.cpp
        ${MONADO_UI_FONT_SOURCE}
        src/monado/update/update_checker.cpp
        src/monado/util/crash_report.cpp
    )
    target_compile_definitions(monado_aurora_host PUBLIC MONADO_HAS_TEST_RPC=1)
    target_include_directories(monado_aurora_host PRIVATE ${MONADO_GENERATED_DIR})
    # Confine Aurora's internal lib/ header path solely to ui_assets.cpp until Aurora exposes a public GX->ImGui view API.
    set_source_files_properties(src/monado/gfx_aurora/ui_assets.cpp PROPERTIES
        INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/extern/aurora/lib")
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
    if (APPLE)
        target_link_libraries(monado_aurora_host PRIVATE "-framework AVFoundation" "-framework CoreMedia"
            "-framework CoreVideo" "-framework Foundation")
    endif ()
    if (WIN32)
        target_link_libraries(monado_aurora_host PRIVATE winhttp ws2_32 dbghelp) # update_checker.cpp, test_rpc.cpp, crash_report.cpp
    endif ()

    # The windowed game. It has its own build of the game's main().
    add_executable(ReplicaMonado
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
        src/monado/test_rpc/game_commands.cpp
    )
    target_compile_definitions(ReplicaMonado PRIVATE MONADO_USE_AURORA_MAIN=1)
    target_link_libraries(ReplicaMonado PRIVATE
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
        target_compile_definitions(ReplicaMonado PRIVATE MONADO_HAS_NOD=1)
        target_link_libraries(ReplicaMonado PRIVATE nod::nod)
    else ()
        message(WARNING "nod not found: ReplicaMonado will not read disc images")
    endif ()

    # The shaders that the game is known to need. Aurora compiles them from the first start on. On
    # Android they are an asset of the app (platforms/android/app/build.gradle).
    if (NOT ANDROID)
        add_custom_target(monado_pipelines
            COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:ReplicaMonado>
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${CMAKE_CURRENT_SOURCE_DIR}/assets/initial_pipeline_cache.db
                $<TARGET_FILE_DIR:ReplicaMonado>
            VERBATIM)
        add_dependencies(ReplicaMonado monado_pipelines)
    endif ()
endif ()

# ---------------------------------------------------------------------------
# Tests. Not part of the default build:
#     cmake --build <dir> --target monado_update_test && <dir>/monado_update_test
# ---------------------------------------------------------------------------
add_executable(monado_update_test EXCLUDE_FROM_ALL src/monado/update/update_checker.cpp)
target_compile_definitions(monado_update_test PRIVATE MONADO_UPDATE_CHECKER_TEST=1)
target_include_directories(monado_update_test PRIVATE ${MONADO_GENERATED_DIR})
target_link_libraries(monado_update_test PRIVATE Threads::Threads $<$<PLATFORM_ID:Windows>:winhttp>)
if (NOT MSVC)
    target_compile_options(monado_update_test PRIVATE -fsanitize=address,undefined
        -fno-sanitize-recover=all)
    target_link_options(monado_update_test PRIVATE -fsanitize=address,undefined)
endif ()

# The unit tests of tests/unit, which need neither the game's files nor a window
enable_testing()
if (MONADO_BUILD_TESTS AND NOT ANDROID)
    add_subdirectory(tests)
endif ()

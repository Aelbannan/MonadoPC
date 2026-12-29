# Android (arm64-v8a, Vulkan 1.1+): builds the game as libmain.so, which SDL's activity loads.
#
# This must run before extern/aurora is added. The Android presets and
# platforms/android/app/build.gradle see to it with
#     -DCMAKE_PROJECT_ReplicaMonado_INCLUDE=<repository>/cmake/Android.cmake
# To have any other Android configuration work too, put this in CMakeLists.txt right after
# project(); both together do no harm:
#     if (ANDROID)
#         include(cmake/Android.cmake)
#     endif ()

if (NOT ANDROID)
    return()
endif ()
include_guard(GLOBAL)

if (NOT ANDROID_ABI STREQUAL "arm64-v8a")
    message(FATAL_ERROR "ReplicaMonado supports only arm64-v8a on Android, not '${ANDROID_ABI}'")
endif ()

set(MONADO_ANDROID_MIN_API 28) # the first with Vulkan 1.1
if (ANDROID_PLATFORM_LEVEL LESS MONADO_ANDROID_MIN_API)
    message(FATAL_ERROR "ReplicaMonado needs ANDROID_PLATFORM=android-${MONADO_ANDROID_MIN_API} or later")
endif ()

if (ANDROID_NDK_MAJOR LESS 29)
    message(FATAL_ERROR "Aurora needs the std::jthread of NDK r29 or later, not r${ANDROID_NDK_MAJOR}")
endif ()

# The object libraries end up in a shared library
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# char is unsigned on ARM Linux, but signed on the Wii and on every other platform of this project
add_compile_options(-fsigned-char)

# The NDK makes an error of printf(text), which the game does
add_compile_options(-Wno-error=format-security)

# Android 15 devices can have 16 KB pages
add_link_options("-Wl,-z,max-page-size=16384")

# ---------------------------------------------------------------------------
# Aurora
# ---------------------------------------------------------------------------
set(AURORA_SDL3_PROVIDER vendor CACHE STRING "Aurora supports no other on Android")
set(AURORA_SDL3_LINKAGE static CACHE STRING "libmain.so contains SDL")
set(AURORA_DAWN_LINKAGE static CACHE STRING "libmain.so contains Dawn")
set(AURORA_NOD_LINKAGE static CACHE STRING "libmain.so contains nod")

# Vulkan only. Aurora caches these as ON for Android; normal variables hide its cache entries.
set(DAWN_ENABLE_OPENGLES OFF)
set(DAWN_ENABLE_DESKTOP_GL OFF)

# There is no prebuilt nod for Android: Corrosion builds it with this Rust target
set(Rust_CARGO_TARGET aarch64-linux-android CACHE STRING "Rust target triple")

# These would find the libraries of the build machine
set(CMAKE_DISABLE_FIND_PACKAGE_PkgConfig ON)
set(CMAKE_DISABLE_FIND_PACKAGE_zstd ON)
set(FT_DISABLE_BZIP2 ON CACHE BOOL "") # Freetype looks for it with pkg-config in its own way

# ---------------------------------------------------------------------------
# libmain.so
# ---------------------------------------------------------------------------

# SDL's activity compares its version with the library's when it starts
function(_monado_android_check_sdl_java)
    set(_ours "${CMAKE_SOURCE_DIR}/platforms/android/app/src/main/java/org/libsdl/app")
    file(GLOB _files RELATIVE "${AURORA_SDL3_JAVA_SOURCE_DIR}/org/libsdl/app"
        "${AURORA_SDL3_JAVA_SOURCE_DIR}/org/libsdl/app/*.java")
    foreach (_file IN LISTS _files)
        execute_process(
            COMMAND ${CMAKE_COMMAND} -E compare_files --ignore-eol
                "${AURORA_SDL3_JAVA_SOURCE_DIR}/org/libsdl/app/${_file}" "${_ours}/${_file}"
            RESULT_VARIABLE _differs
            OUTPUT_QUIET ERROR_QUIET)
        if (_differs)
            message(WARNING "${_ours}/${_file} is not from the SDL release that Aurora uses. "
                "Run platforms/android/scripts/sync-sdl-java.sh.")
            return()
        endif ()
    endforeach ()
endfunction()

# CMakeLists.txt makes ReplicaMonado an executable, but an Android app needs a shared library: this one
# is built from the same parts. Runs at the end of CMakeLists.txt, when ReplicaMonado is complete.
function(_monado_android_add_library)
    if (NOT TARGET ReplicaMonado)
        return() # MONADO_ENABLE_AURORA is off
    endif ()

    get_target_property(_sources ReplicaMonado SOURCES)
    # CMake returns the regular expression in this entry with its backslashes replaced
    list(FILTER _sources EXCLUDE REGEX "FILTER:.*TARGET_OBJECTS:monado_kyoshin>")
    add_library(monado_android SHARED
        "$<FILTER:$<TARGET_OBJECTS:monado_kyoshin>,EXCLUDE,/kyoshin/main[.]cpp[.]>"
        ${_sources}
    )
    foreach (_property COMPILE_DEFINITIONS COMPILE_OPTIONS INCLUDE_DIRECTORIES
            LINK_LIBRARIES LINK_OPTIONS)
        get_target_property(_value ReplicaMonado ${_property})
        if (_value)
            set_property(TARGET monado_android PROPERTY ${_property} "${_value}")
        endif ()
    endforeach ()
    set_target_properties(monado_android PROPERTIES OUTPUT_NAME main)
    target_link_options(monado_android PRIVATE
        # Only Java refers to this function, so the linker would leave it out of the library
        "-Wl,-u,SDL_main"
        # Or a missing symbol is only noticed on the device
        "-Wl,--no-undefined"
    )
    target_link_libraries(monado_android PRIVATE android log)

    set_target_properties(ReplicaMonado ReplicaMonado_headless PROPERTIES EXCLUDE_FROM_ALL ON)

    _monado_android_check_sdl_java()
endfunction()

cmake_language(DEFER DIRECTORY "${CMAKE_SOURCE_DIR}" CALL _monado_android_add_library)

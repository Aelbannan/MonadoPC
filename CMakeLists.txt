cmake_minimum_required(VERSION 3.25)

project(MonadoPC LANGUAGES C CXX)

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
endif ()

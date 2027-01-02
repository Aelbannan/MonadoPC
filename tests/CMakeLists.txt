# Unit tests that need neither the game's files nor a window:
#     cmake --build <dir> --target monado_unit_tests && ctest --test-dir <dir> --output-on-failure
#
# Each test compiles the sources that it looks at instead of taking the objects of the game, so that
# the sanitizers see them and nothing else of the game has to be linked.

# ---------------------------------------------------------------------------
# Sanitizers
# ---------------------------------------------------------------------------
if (MSVC)
    set(_monado_sanitize_default OFF) # their runtime does not go with the debug one
else ()
    set(_monado_sanitize_default ON)
endif ()
option(MONADO_TESTS_SANITIZE "Build the unit tests with ASan and UBSan" ${_monado_sanitize_default})

add_library(monado_test_options INTERFACE)
if (MONADO_TESTS_SANITIZE)
    set(_monado_sanitize_flags -fsanitize=address,undefined -fno-sanitize-recover=all)
    # Some Linux distributions have the runtime in a package that clang only recommends
    include(CheckCXXSourceCompiles)
    set(CMAKE_REQUIRED_FLAGS "-fsanitize=address,undefined")
    set(CMAKE_REQUIRED_LINK_OPTIONS -fsanitize=address,undefined)
    check_cxx_source_compiles("int main() { return 0; }" MONADO_HAS_SANITIZERS)
    unset(CMAKE_REQUIRED_FLAGS)
    unset(CMAKE_REQUIRED_LINK_OPTIONS)
    if (MONADO_HAS_SANITIZERS)
        target_compile_options(monado_test_options INTERFACE
            ${_monado_sanitize_flags} -fno-omit-frame-pointer
            $<$<CONFIG:Debug>:-O1>) # what ASan advises: without any, the CRCs take seconds
        target_link_options(monado_test_options INTERFACE -fsanitize=address,undefined)
    else ()
        message(WARNING "The compiler has no ASan and UBSan: building the unit tests without them")
    endif ()
endif ()

add_custom_target(monado_unit_tests)

# monado_add_unit_test(<name> SOURCES <file>... [LIBRARIES <target>...])
function (monado_add_unit_test name)
    cmake_parse_arguments(PARSE_ARGV 1 arg "" "" "SOURCES;LIBRARIES")
    add_executable(${name} ${arg_SOURCES})
    target_link_libraries(${name} PRIVATE ${arg_LIBRARIES} monado_test_options)
    add_dependencies(monado_unit_tests ${name})
    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES TIMEOUT 60 LABELS unit)
endfunction ()

# ---------------------------------------------------------------------------
# What the tests of the game's own code share
# ---------------------------------------------------------------------------
add_library(monado_test_os STATIC
    ${CMAKE_SOURCE_DIR}/src/monado/os/arena.cpp
    ${CMAKE_SOURCE_DIR}/src/monado/os/interrupt.cpp
    ${CMAKE_SOURCE_DIR}/src/monado/os/mutex.cpp
    ${CMAKE_SOURCE_DIR}/src/monado/os/report.cpp
    ${CMAKE_SOURCE_DIR}/src/monado/os/system.cpp
    ${CMAKE_SOURCE_DIR}/src/monado/os/thread.cpp
    ${CMAKE_SOURCE_DIR}/src/monado/os/time.cpp
)
target_link_libraries(monado_test_os PUBLIC monado_common Threads::Threads monado_test_options)

# ---------------------------------------------------------------------------
# The tests
# ---------------------------------------------------------------------------
monado_add_unit_test(test_picture_pace SOURCES
    unit/test_picture_pace.cpp
)
target_include_directories(test_picture_pace PRIVATE ${CMAKE_SOURCE_DIR}/libs/monolib/include)

monado_add_unit_test(test_curved_triangles SOURCES unit/test_curved_triangles.cpp)
target_include_directories(test_curved_triangles PRIVATE ${CMAKE_SOURCE_DIR}/libs/monolib/include)

monado_add_unit_test(test_background_work SOURCES unit/test_background_work.cpp)
target_include_directories(test_background_work PRIVATE ${CMAKE_SOURCE_DIR}/libs/monolib/include)

monado_add_unit_test(test_recording_timeline SOURCES unit/test_recording_timeline.cpp)

monado_add_unit_test(test_config SOURCES
    unit/test_config.cpp
    ${CMAKE_SOURCE_DIR}/src/monado/config/config.cpp
    ${CMAKE_SOURCE_DIR}/src/monado/config/graphics_presets.cpp
)
target_include_directories(test_config PRIVATE ${CMAKE_SOURCE_DIR}/include)

monado_add_unit_test(test_timings
    SOURCES
        unit/test_timings.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/timings/timings.cpp
    LIBRARIES Threads::Threads
)
target_include_directories(test_timings PRIVATE ${CMAKE_SOURCE_DIR}/include)

monado_add_unit_test(test_update_semver
    SOURCES
        unit/test_update_semver.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/update/update_checker.cpp
    LIBRARIES Threads::Threads $<$<PLATFORM_ID:Windows>:winhttp>
)
target_include_directories(test_update_semver PRIVATE
    ${CMAKE_SOURCE_DIR}/src ${MONADO_GENERATED_DIR})

monado_add_unit_test(test_baked_shading SOURCES unit/test_baked_shading.cpp)
target_link_libraries(test_baked_shading PRIVATE monado_common)

monado_add_unit_test(test_improved_party_ai
    SOURCES
        unit/test_improved_party_ai.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/gambits/gambits.cpp
)
target_include_directories(test_improved_party_ai PRIVATE ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/include)

monado_add_unit_test(test_character_shadows SOURCES unit/test_character_shadows.cpp)
target_link_libraries(test_character_shadows PRIVATE monado_common)

monado_add_unit_test(test_maps SOURCES unit/test_maps.cpp)
target_include_directories(test_maps PRIVATE ${CMAKE_SOURCE_DIR}/include)
monado_add_unit_test(test_scenery_lamps SOURCES unit/test_scenery_lamps.cpp)
target_link_libraries(test_scenery_lamps PRIVATE monado_common)

monado_add_unit_test(test_wall_map SOURCES unit/test_wall_map.cpp)
target_include_directories(test_wall_map PRIVATE ${CMAKE_SOURCE_DIR}/include)

monado_add_unit_test(test_water_bounds SOURCES unit/test_water_bounds.cpp)
target_include_directories(test_water_bounds PRIVATE ${CMAKE_SOURCE_DIR}/include)

monado_add_unit_test(test_map_distance SOURCES unit/test_map_distance.cpp)
target_link_libraries(test_map_distance PRIVATE monado_common)

monado_add_unit_test(test_procedural_cave
    SOURCES
        unit/test_procedural_cave.cpp
        ${CMAKE_SOURCE_DIR}/src/kyoshin/cf/ProceduralCaveGen.cpp
        ${CMAKE_SOURCE_DIR}/libs/monolib/src/coli/CColiTriTree.cpp
        ${CMAKE_SOURCE_DIR}/libs/monolib/src/coli/CColiMoverState.cpp
        ${CMAKE_SOURCE_DIR}/libs/monolib/src/scn/ScnColiHits.cpp
        ${CMAKE_SOURCE_DIR}/libs/monolib/src/scn/CWalkGraph.cpp
        ${CMAKE_SOURCE_DIR}/libs/monolib/src/scn/CWalkerPool.cpp
        ${CMAKE_SOURCE_DIR}/libs/monolib/src/math/CVec3.cpp
        ${CMAKE_SOURCE_DIR}/libs/monolib/src/math/CMat34.cpp
        ${CMAKE_SOURCE_DIR}/libs/monolib/src/math/MathConstants.cpp
        ${CMAKE_SOURCE_DIR}/libs/monolib/src/math/FloatUtils.cpp
        ${CMAKE_SOURCE_DIR}/libs/monolib/src/util/MemManager.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/os/cache.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/mtx/mtx.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/mtx/vec_quat.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/config/config.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/config/graphics_presets.cpp
        ${CMAKE_SOURCE_DIR}/libs/nw4r/src/math/math_triangular.cpp
        ${CMAKE_SOURCE_DIR}/libs/nw4r/src/math/math_arithmetic.cpp
        ${CMAKE_SOURCE_DIR}/libs/nw4r/src/math/math_types.cpp
    LIBRARIES monado_test_os
)
target_link_libraries(test_procedural_cave PRIVATE monado_common)

monado_add_unit_test(test_os_and_arena
    SOURCES unit/test_os_and_arena.cpp
    LIBRARIES monado_test_os
)

# Has the options that all targets have: cmake/KeepDestructorStores.cmake
monado_add_unit_test(test_destructor_stores SOURCES unit/test_destructor_stores.cpp)

monado_add_unit_test(test_mem_regions
    SOURCES
        unit/test_mem_regions.cpp
        ${CMAKE_SOURCE_DIR}/libs/monolib/src/util/MemManager.cpp
    LIBRARIES monado_test_os
)

monado_add_unit_test(test_save_and_items
    SOURCES
        unit/test_save_and_items.cpp
        ${CMAKE_SOURCE_DIR}/libs/monolib/src/util/MemManager.cpp
    LIBRARIES monado_test_os
)

monado_add_unit_test(test_shared_settings
    SOURCES
        unit/test_shared_settings.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/config/shared_settings.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/config/config.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/config/graphics_presets.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/profiles/profiles.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/save/enhanced_save.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/transmog/transmog.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/gambits/gambits.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/loadouts/loadouts.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/fs/nand.cpp
        ${CMAKE_SOURCE_DIR}/libs/monolib/src/util/MemManager.cpp
    LIBRARIES monado_test_os
)

monado_add_unit_test(test_profiles
    SOURCES
        unit/test_profiles.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/profiles/profiles.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/save/enhanced_save.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/transmog/transmog.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/gambits/gambits.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/loadouts/loadouts.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/fs/nand.cpp
        ${CMAKE_SOURCE_DIR}/libs/monolib/src/util/MemManager.cpp
    LIBRARIES monado_test_os
)

monado_add_unit_test(test_enhanced_save
    SOURCES
        unit/test_enhanced_save.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/save/enhanced_save.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/transmog/transmog.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/gambits/gambits.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/loadouts/loadouts.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/profiles/profiles.cpp
    LIBRARIES monado_test_os
)

monado_add_unit_test(test_transmog
    SOURCES
        unit/test_transmog.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/transmog/transmog.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/gambits/gambits.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/loadouts/loadouts.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/profiles/profiles.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/save/enhanced_save.cpp
    LIBRARIES monado_test_os
)

monado_add_unit_test(test_loadouts
    SOURCES
        unit/test_loadouts.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/gambits/gambits.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/loadouts/loadouts.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/transmog/transmog.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/profiles/profiles.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/save/enhanced_save.cpp
    LIBRARIES monado_test_os
)
target_include_directories(test_loadouts PRIVATE ${CMAKE_SOURCE_DIR}/src)

monado_add_unit_test(test_expert_mode
    SOURCES
        unit/test_expert_mode.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/transmog/transmog.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/gambits/gambits.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/loadouts/loadouts.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/profiles/profiles.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/save/enhanced_save.cpp
    LIBRARIES monado_test_os
)

monado_add_unit_test(test_bestiary
    SOURCES
        unit/test_bestiary.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/transmog/transmog.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/gambits/gambits.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/loadouts/loadouts.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/profiles/profiles.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/save/enhanced_save.cpp
    LIBRARIES monado_test_os
)

monado_add_unit_test(test_camera_lock
    SOURCES
        unit/test_camera_lock.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/transmog/transmog.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/gambits/gambits.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/loadouts/loadouts.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/profiles/profiles.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/save/enhanced_save.cpp
    LIBRARIES monado_test_os
)

monado_add_unit_test(test_time_attack
    SOURCES
        unit/test_time_attack.cpp
)
target_include_directories(test_time_attack PRIVATE ${CMAKE_SOURCE_DIR}/include)

monado_add_unit_test(test_battle_swap
    SOURCES
        unit/test_battle_swap.cpp
)
target_include_directories(test_battle_swap PRIVATE ${CMAKE_SOURCE_DIR}/src)

monado_add_unit_test(test_art_cancel
    SOURCES
        unit/test_art_cancel.cpp
)
target_include_directories(test_art_cancel PRIVATE ${CMAKE_SOURCE_DIR}/src)

monado_add_unit_test(test_hitstop
    SOURCES
        unit/test_hitstop.cpp
)
target_include_directories(test_hitstop PRIVATE ${CMAKE_SOURCE_DIR}/src)

monado_add_unit_test(test_arachnophobia
    SOURCES
        unit/test_arachnophobia.cpp
        ${CMAKE_SOURCE_DIR}/libs/monolib/src/scn/SlimeMotion.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/config/shared_settings.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/config/config.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/config/graphics_presets.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/profiles/profiles.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/save/enhanced_save.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/transmog/transmog.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/gambits/gambits.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/loadouts/loadouts.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/fs/nand.cpp
        ${CMAKE_SOURCE_DIR}/libs/monolib/src/util/MemManager.cpp
    LIBRARIES monado_test_os
)
target_include_directories(test_arachnophobia PRIVATE ${CMAKE_SOURCE_DIR}/libs/monolib/src)

monado_add_unit_test(test_slime_model
    SOURCES
        unit/test_slime_model.cpp
        ${MONADO_SLIME_MODEL_SOURCE}
        ${CMAKE_SOURCE_DIR}/libs/monolib/src/scn/SlimeMotion.cpp
        ${CMAKE_SOURCE_DIR}/libs/monolib/src/scn/SlimeRig.cpp
        ${CMAKE_SOURCE_DIR}/libs/nw4r/src/g3d/res/g3d_rescommon.cpp
        ${CMAKE_SOURCE_DIR}/libs/nw4r/src/g3d/res/g3d_resdict.cpp
    LIBRARIES monado_test_os
)
# The directory above writes that source
set_source_files_properties(${MONADO_SLIME_MODEL_SOURCE} PROPERTIES GENERATED TRUE)
add_dependencies(test_slime_model monado_slime_model_source)
target_include_directories(test_slime_model PRIVATE ${CMAKE_SOURCE_DIR}/libs/monolib/src)

monado_add_unit_test(test_bdat_extend
    SOURCES
        unit/test_bdat_extend.cpp
        ${CMAKE_SOURCE_DIR}/src/kyoshin/plugin/CBdat.cpp
        ${CMAKE_SOURCE_DIR}/src/kyoshin/plugin/BdatExtend.cpp
)
target_link_libraries(test_bdat_extend PRIVATE monado_common)
target_include_directories(test_bdat_extend PRIVATE ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/libs/monolib/include)

monado_add_unit_test(test_custom_statuses
    SOURCES
        unit/test_custom_statuses.cpp
        ${CMAKE_SOURCE_DIR}/src/kyoshin/cf/CustomStatuses.cpp
        ${CMAKE_SOURCE_DIR}/src/kyoshin/plugin/CBdat.cpp
        ${CMAKE_SOURCE_DIR}/src/kyoshin/plugin/BdatExtend.cpp
)
target_link_libraries(test_custom_statuses PRIVATE monado_common)
target_include_directories(test_custom_statuses PRIVATE ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/libs/monolib/include)

monado_add_unit_test(test_enhanced_arts
    SOURCES
        unit/test_enhanced_arts.cpp
)
target_link_libraries(test_enhanced_arts PRIVATE monado_common)
target_include_directories(test_enhanced_arts PRIVATE ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/libs/monolib/include)

monado_add_unit_test(test_enhanced_battle_fixes
    SOURCES
        unit/test_enhanced_battle_fixes.cpp
)
target_link_libraries(test_enhanced_battle_fixes PRIVATE monado_common)
target_include_directories(test_enhanced_battle_fixes PRIVATE ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/libs/monolib/include)

monado_add_unit_test(test_enhanced_chain
    SOURCES
        unit/test_enhanced_chain.cpp
)
target_link_libraries(test_enhanced_chain PRIVATE monado_common)
target_include_directories(test_enhanced_chain PRIVATE ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/libs/monolib/include)

monado_add_unit_test(test_topple_lockout
    SOURCES
        unit/test_topple_lockout.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/gambits/gambits.cpp
)
target_link_libraries(test_topple_lockout PRIVATE monado_common)
target_include_directories(test_topple_lockout PRIVATE ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/include ${CMAKE_SOURCE_DIR}/libs/monolib/include)

monado_add_unit_test(test_elemental_auto_attack
    SOURCES
        unit/test_elemental_auto_attack.cpp
)
target_link_libraries(test_elemental_auto_attack PRIVATE monado_common)
target_include_directories(test_elemental_auto_attack PRIVATE ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/libs/monolib/include)

monado_add_unit_test(test_gem_registry
    SOURCES
        unit/test_gem_registry.cpp
)
target_link_libraries(test_gem_registry PRIVATE monado_common)
target_include_directories(test_gem_registry PRIVATE ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/libs/monolib/include)

monado_add_unit_test(test_crash_report
    SOURCES
        unit/test_crash_report.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/util/crash_report.cpp
)
target_include_directories(test_crash_report PRIVATE ${CMAKE_SOURCE_DIR}/src)
if (WIN32)
    target_link_libraries(test_crash_report PRIVATE dbghelp)
endif ()

monado_add_unit_test(test_chance_arts
    SOURCES
        unit/test_chance_arts.cpp
)
target_include_directories(test_chance_arts PRIVATE ${CMAKE_SOURCE_DIR}/src)

monado_add_unit_test(test_status_icons
    SOURCES
        unit/test_status_icons.cpp
)
target_link_libraries(test_status_icons PRIVATE monado_common)
target_include_directories(test_status_icons PRIVATE ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/include ${CMAKE_SOURCE_DIR}/libs/monolib/include)

monado_add_unit_test(test_enemy_nameplate
    SOURCES
        unit/test_enemy_nameplate.cpp
)
target_include_directories(test_enemy_nameplate PRIVATE ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/include)

monado_add_unit_test(test_field_sprint
    SOURCES
        unit/test_field_sprint.cpp
)
target_include_directories(test_field_sprint PRIVATE ${CMAKE_SOURCE_DIR}/src)

monado_add_unit_test(test_coop_qte
    SOURCES
        unit/test_coop_qte.cpp
)
target_include_directories(test_coop_qte PRIVATE ${CMAKE_SOURCE_DIR}/src)

monado_add_unit_test(test_fs_and_formats
    SOURCES
        unit/test_fs_and_formats.cpp
        unit/game_stubs.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/fs/arc.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/fs/disc_nod.cpp
        ${CMAKE_SOURCE_DIR}/src/monado/fs/dvd.cpp
        ${CMAKE_SOURCE_DIR}/libs/monolib/src/util/CPathUtil.cpp
        ${CMAKE_SOURCE_DIR}/libs/monolib/src/util/MemManager.cpp
        ${CMAKE_SOURCE_DIR}/libs/monolib/src/work/CWorkSystemPack.cpp
        ${CMAKE_SOURCE_DIR}/libs/monolib/src/work/CWorkThread.cpp
        ${CMAKE_SOURCE_DIR}/libs/nw4r/src/ut/ut_DvdFileStream.cpp
        ${CMAKE_SOURCE_DIR}/libs/nw4r/src/ut/ut_FilePosition.cpp
        ${CMAKE_SOURCE_DIR}/libs/nw4r/src/ut/ut_FileStream.cpp
        ${CMAKE_SOURCE_DIR}/libs/nw4r/src/ut/ut_IOStream.cpp
    LIBRARIES monado_test_os
)

# MemManager.cpp replaces the plain operators new and delete with malloc and free, but not the sized
# ones, which the C++ library also calls. ASan would report each such pair on Linux.
set_tests_properties(test_save_and_items test_fs_and_formats test_procedural_cave test_profiles test_enhanced_save
    test_shared_settings test_arachnophobia test_mem_regions PROPERTIES
    ENVIRONMENT "ASAN_OPTIONS=alloc_dealloc_mismatch=0")

# Copyright (C) 2026 UKO_Productions
# SPDX-License-Identifier: GPL-3.0-or-later

# l4d2conv: host-side (PC / WSL) map conversion tools. Builds with the native compiler,
# NOT the Vita toolchain.
#
#   cmake -S tools/l4d2conv -B build/host -DCMAKE_BUILD_TYPE=Release
#   cmake --build build/host -j
#   ctest --test-dir build/host --output-on-failure
cmake_minimum_required(VERSION 3.16)
project(l4d2conv LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

set(L4D2_GAME_DIR "/mnt/g/SteamLibrary/steamapps/common/Left 4 Dead 2" CACHE PATH
    "Default Left 4 Dead 2 install root (folder containing left4dead2/gameinfo.txt)")

get_filename_component(L4D2VITA_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
# Where the tools write without -o. What people download names no folder of the PC it was built on.
set(L4D2CONV_OUT_DIR "${L4D2VITA_ROOT}/assets/converted")
if(WIN32)
  set(L4D2_GAME_DIR "")
  set(L4D2CONV_OUT_DIR "converted")
endif()

add_library(l4d2conv_core STATIC
  src/kv.cpp
  src/vmf.cpp
  src/vmf_stats.cpp
  src/geom.cpp
  src/disp.cpp
  src/bsp.cpp
  src/bspmesh.cpp
  src/mdl.cpp
  src/studio.cpp
  src/ttf.cpp
  src/infected_material.cpp
  src/chr_writer.cpp
  src/phy.cpp
  src/dmx.cpp
  src/pcf_convert.cpp
  ${L4D2VITA_ROOT}/source/shared/sprite_shape.cpp
  src/sound_convert.cpp
  src/scenes.cpp
  src/faces.cpp
  src/props.cpp
  src/settle.cpp
  src/physconv.cpp
  src/rope_texture.cpp
  src/breakmodels.cpp
  src/spawnpick.cpp
  src/lampfile.cpp
  src/look.cpp
  src/proplight.cpp
  src/mesh.cpp
  src/preview.cpp
  src/vpk.cpp
  src/gamefs.cpp
  src/ice.cpp
  src/vmt.cpp
  src/vtf.cpp
  src/envmap.cpp
  src/assets.cpp
  src/vmap_writer.cpp
  src/fog.cpp
  src/nav.cpp
)
target_include_directories(l4d2conv_core PUBLIC src ${L4D2VITA_ROOT}/source/shared)
target_compile_options(l4d2conv_core PRIVATE -Wall -Wextra -Wpedantic)

add_executable(vmfinfo src/vmfinfo_main.cpp)
target_link_libraries(vmfinfo PRIVATE l4d2conv_core)
target_compile_options(vmfinfo PRIVATE -Wall -Wextra -Wpedantic)

add_executable(vmf2obj src/vmf2obj_main.cpp)
target_link_libraries(vmf2obj PRIVATE l4d2conv_core)
target_compile_definitions(vmf2obj PRIVATE L4D2CONV_DEFAULT_GAME_DIR="${L4D2_GAME_DIR}")

add_executable(chrconv src/chrconv_main.cpp ${L4D2VITA_ROOT}/source/game/population.cpp ${L4D2VITA_ROOT}/source/game/cutouts.cpp)
target_include_directories(chrconv PRIVATE ${L4D2VITA_ROOT}/source/game)
target_link_libraries(chrconv PRIVATE l4d2conv_core)
target_compile_options(chrconv PRIVATE -Wall -Wextra -Wpedantic)
target_compile_definitions(chrconv PRIVATE L4D2CONV_DEFAULT_GAME_DIR="${L4D2_GAME_DIR}"
  L4D2CONV_DEFAULT_OUT_DIR="${L4D2CONV_OUT_DIR}")

# v0.52: the script VM (Squirrel 3, third_party/squirrel3); mapconv runs the map fixes (v0.53.6).
file(GLOB SQUIRREL_SOURCES ${L4D2VITA_ROOT}/third_party/squirrel3/squirrel/*.cpp ${L4D2VITA_ROOT}/third_party/squirrel3/sqstdlib/*.cpp)
add_library(squirrel3 STATIC ${SQUIRREL_SOURCES})
target_include_directories(squirrel3 PUBLIC ${L4D2VITA_ROOT}/third_party/squirrel3/include)
target_compile_options(squirrel3 PRIVATE -w)
add_executable(mapconv src/mapconv_main.cpp src/water.cpp src/bodies.cpp ${L4D2VITA_ROOT}/source/game/vscript.cpp ${L4D2VITA_ROOT}/source/game/entities.cpp ${L4D2VITA_ROOT}/source/game/entities_small.cpp ${L4D2VITA_ROOT}/source/game/entities_lamps.cpp
  ${L4D2VITA_ROOT}/source/game/collision.cpp ${L4D2VITA_ROOT}/source/game/rope.cpp ${L4D2VITA_ROOT}/source/game/ragdoll.cpp ${L4D2VITA_ROOT}/source/anim/pose.cpp ${L4D2VITA_ROOT}/source/anim/jiggle.cpp ${L4D2VITA_ROOT}/source/anim/animator.cpp)
target_include_directories(mapconv PRIVATE ${L4D2VITA_ROOT}/source ${L4D2VITA_ROOT}/source/game ${L4D2VITA_ROOT}/source/anim ${L4D2VITA_ROOT}/source/shared
  ${L4D2VITA_ROOT}/source/platform)
target_link_libraries(mapconv PRIVATE l4d2conv_core squirrel3)
target_compile_options(mapconv PRIVATE -Wall -Wextra -Wpedantic)
target_compile_definitions(mapconv PRIVATE L4D2CONV_DEFAULT_GAME_DIR="${L4D2_GAME_DIR}"
  L4D2CONV_DEFAULT_OUT_DIR="${L4D2CONV_OUT_DIR}")

# Task 24b: game files copied byte for byte (instructor lessons, English text).
add_executable(gamefile src/gamefile_main.cpp)
target_link_libraries(gamefile PRIVATE l4d2conv_core)
target_compile_options(gamefile PRIVATE -Wall -Wextra -Wpedantic)
target_compile_definitions(gamefile PRIVATE L4D2CONV_DEFAULT_GAME_DIR="${L4D2_GAME_DIR}"
  L4D2CONV_DEFAULT_OUT_DIR="${L4D2CONV_OUT_DIR}")

# Task 24b: HUD assets (instructor icons and font) from the user's install.
add_executable(hudconv src/hudconv_main.cpp)
target_link_libraries(hudconv PRIVATE l4d2conv_core)
target_compile_options(hudconv PRIVATE -Wall -Wextra)
target_compile_definitions(hudconv PRIVATE L4D2CONV_DEFAULT_GAME_DIR="${L4D2_GAME_DIR}"
  L4D2CONV_DEFAULT_OUT_DIR="${L4D2CONV_OUT_DIR}")

# v1.0.0 the app's package (VPK), with pictures from the user's install.
add_executable(appconv src/appconv_main.cpp src/packing.cpp)
target_link_libraries(appconv PRIVATE l4d2conv_core)
target_compile_options(appconv PRIVATE -Wall -Wextra)
target_compile_definitions(appconv PRIVATE L4D2CONV_DEFAULT_GAME_DIR="${L4D2_GAME_DIR}")

# Task 25: particle systems.
add_executable(pcfconv src/pcfconv_main.cpp ${L4D2VITA_ROOT}/source/game/cutouts.cpp)
target_link_libraries(pcfconv PRIVATE l4d2conv_core)
target_compile_options(pcfconv PRIVATE -Wall -Wextra)
target_compile_definitions(pcfconv PRIVATE L4D2CONV_DEFAULT_GAME_DIR="${L4D2_GAME_DIR}"
  L4D2CONV_DEFAULT_OUT_DIR="${L4D2CONV_OUT_DIR}")

# Task 26: sounds.
add_executable(sndconv src/sndconv_main.cpp)
target_link_libraries(sndconv PRIVATE l4d2conv_core)
target_compile_options(sndconv PRIVATE -Wall -Wextra)
target_compile_definitions(sndconv PRIVATE L4D2CONV_DEFAULT_GAME_DIR="${L4D2_GAME_DIR}"
  L4D2CONV_DEFAULT_OUT_DIR="${L4D2CONV_OUT_DIR}")

# Task 16a: the one command users run over their install (docs/SPEC_filesystem.md).
add_executable(l4d2vita-convert src/convert_main.cpp)
target_link_libraries(l4d2vita-convert PRIVATE l4d2conv_core)
target_compile_options(l4d2vita-convert PRIVATE -Wall -Wextra)

add_executable(vmapinfo src/vmapinfo_main.cpp)
target_link_libraries(vmapinfo PRIVATE l4d2conv_core)
target_compile_options(vmapinfo PRIVATE -Wall -Wextra -Wpedantic)
target_compile_options(vmf2obj PRIVATE -Wall -Wextra -Wpedantic)

# The converter window (Windows only): runs the tools above, which sit beside it.
if(WIN32)
  # v1.0.6 one program: the window with all the tools in it (tools/converter_gui/tools.h). The same sources as the tools'
  # own programs above, each main() under the tool's name.
  enable_language(RC)
  set(GUI ${L4D2VITA_ROOT}/tools/converter_gui)
  file(STRINGS ${GUI}/converter_gui.cpp CONVERTER_VERSION REGEX "kAppVersion = L\"")
  string(REGEX REPLACE ".*L\"([0-9.]+)\".*" "\\1" CONVERTER_VERSION "${CONVERTER_VERSION}")
  string(REPLACE "." ";" CONVERTER_PARTS "${CONVERTER_VERSION}")
  list(GET CONVERTER_PARTS 0 CONVERTER_MAJOR)
  list(GET CONVERTER_PARTS 1 CONVERTER_MINOR)
  list(GET CONVERTER_PARTS 2 CONVERTER_PATCH)
  configure_file(${GUI}/converter_version.h.in ${CMAKE_CURRENT_BINARY_DIR}/gui/converter_version.h @ONLY)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${GUI}/converter_gui.cpp)
  set(TOOL_OBJECTS)
  set(TOOL_SOURCES_TAKEN)
  foreach(t mapconv sndconv pcfconv chrconv hudconv gamefile appconv)
    get_target_property(tool_sources ${t} SOURCES)
    get_target_property(tool_includes ${t} INCLUDE_DIRECTORIES)
    get_target_property(tool_definitions ${t} COMPILE_DEFINITIONS)
    if(TOOL_SOURCES_TAKEN)
      list(REMOVE_ITEM tool_sources ${TOOL_SOURCES_TAKEN})  # v1.1.0 what two tools share is linked once
    endif()
    list(APPEND TOOL_SOURCES_TAKEN ${tool_sources})
    add_library(${t}_in_window OBJECT ${tool_sources})
    target_include_directories(${t}_in_window PRIVATE src ${L4D2VITA_ROOT}/source/shared ${L4D2VITA_ROOT}/third_party/squirrel3/include)
    if(tool_includes)
      target_include_directories(${t}_in_window PRIVATE ${tool_includes})
    endif()
    target_compile_definitions(${t}_in_window PRIVATE main=${t}_main ${tool_definitions})
    list(APPEND TOOL_OBJECTS $<TARGET_OBJECTS:${t}_in_window>)
  endforeach()
  add_executable(L4D2VitaConverter WIN32 ${GUI}/converter_gui.cpp ${GUI}/converter_gui.rc ${TOOL_OBJECTS})
  target_include_directories(L4D2VitaConverter PRIVATE ${GUI} ${CMAKE_CURRENT_BINARY_DIR}/gui)
  target_compile_options(L4D2VitaConverter PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-Wall -Wextra>)
  target_link_options(L4D2VitaConverter PRIVATE -municode)
  target_link_libraries(L4D2VitaConverter PRIVATE l4d2conv_core squirrel3 comctl32 shell32 ole32 uuid advapi32)
endif()

# --- tests ---
option(L4D2CONV_TESTS "Build host unit tests" ON)
if(L4D2CONV_TESTS)
  enable_testing()
  set(TEST_DIR "${L4D2VITA_ROOT}/tests/host")

  foreach(t kv_test vmf_test geom_test assets_test look_test vmap_test bsp_realdata_test)
    add_executable(${t} ${TEST_DIR}/${t}.cpp)
    target_include_directories(${t} PRIVATE ${TEST_DIR})
    target_link_libraries(${t} PRIVATE l4d2conv_core)
    target_compile_options(${t} PRIVATE -Wall -Wextra)
    add_test(NAME ${t} COMMAND ${t})
  endforeach()

  target_include_directories(look_test PRIVATE ${L4D2VITA_ROOT}/source/render)
  target_compile_definitions(vmf_test PRIVATE TEST_DATA_DIR="${L4D2VITA_ROOT}/tests/data")
  target_compile_definitions(geom_test PRIVATE TEST_DATA_DIR="${L4D2VITA_ROOT}/tests/data"
    TEST_TMP_DIR="${CMAKE_CURRENT_BINARY_DIR}")
  target_compile_definitions(assets_test PRIVATE TEST_TMP_DIR="${CMAKE_CURRENT_BINARY_DIR}")
  target_compile_definitions(vmap_test PRIVATE TEST_DATA_DIR="${L4D2VITA_ROOT}/tests/data" L4D2VITA_ROOT="${L4D2VITA_ROOT}")
  target_compile_definitions(bsp_realdata_test PRIVATE L4D2_GAME_DIR="${L4D2_GAME_DIR}")
  set_tests_properties(bsp_realdata_test PROPERTIES TIMEOUT 900)

  # Platform-independent parts of the Vita runtime (source/), compiled for the host.
  # v1.0.0 what the converter packs the app with.
  add_executable(packing_test ${TEST_DIR}/packing_test.cpp src/packing.cpp)
  target_include_directories(packing_test PRIVATE ${TEST_DIR} src)
  target_compile_options(packing_test PRIVATE -Wall -Wextra)
  add_test(NAME packing_test COMMAND packing_test)

  add_executable(platform_test ${TEST_DIR}/platform_test.cpp ${L4D2VITA_ROOT}/source/platform/input_common.cpp)
  target_include_directories(platform_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/platform ${L4D2VITA_ROOT}/source/render)
  target_compile_options(platform_test PRIVATE -Wall -Wextra)
  add_test(NAME platform_test COMMAND platform_test)

  add_executable(render_math_test ${TEST_DIR}/render_math_test.cpp)
  target_include_directories(render_math_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/render)
  target_compile_options(render_math_test PRIVATE -Wall -Wextra)
  add_test(NAME render_math_test COMMAND render_math_test)

  # v0.66.4 how bright the scene is shown (source/game/auto_exposure.h).
  add_executable(exposure_test ${TEST_DIR}/exposure_test.cpp)
  target_include_directories(exposure_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/game)
  target_compile_options(exposure_test PRIVATE -Wall -Wextra)
  add_test(NAME exposure_test COMMAND exposure_test)

  # v0.66.0 the file of compiled shaders (source/shared/shader_store.h).
  add_executable(shader_store_test ${TEST_DIR}/shader_store_test.cpp)
  target_include_directories(shader_store_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/shared)
  target_compile_options(shader_store_test PRIVATE -Wall -Wextra)
  add_test(NAME shader_store_test COMMAND shader_store_test)
  # v1.0.6 what of an effect's pictures there is to see (source/shared/sprite_shape.h).
  add_executable(sprite_shape_test ${TEST_DIR}/sprite_shape_test.cpp)
  target_include_directories(sprite_shape_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/shared)
  target_link_libraries(sprite_shape_test PRIVATE l4d2conv_core)
  target_compile_options(sprite_shape_test PRIVATE -Wall -Wextra)
  add_test(NAME sprite_shape_test COMMAND sprite_shape_test)

  # v0.66.0 the light on a held or hanging survivor (source/game/cinematic_light.h).
  add_executable(cinematic_light_test ${TEST_DIR}/cinematic_light_test.cpp)
  target_include_directories(cinematic_light_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source)
  target_compile_options(cinematic_light_test PRIVATE -Wall -Wextra)
  add_test(NAME cinematic_light_test COMMAND cinematic_light_test)

  # v0.66.0 the screen effects of being down, pinned, biled, ... (source/game/screen_effect.h).
  add_executable(screen_effect_test ${TEST_DIR}/screen_effect_test.cpp)
  target_include_directories(screen_effect_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source)
  target_compile_options(screen_effect_test PRIVATE -Wall -Wextra)
  add_test(NAME screen_effect_test COMMAND screen_effect_test)

  # v0.66.0 the blood under a survivor who is down or killed (source/game/blood_pool.h).
  add_executable(blood_pool_test ${TEST_DIR}/blood_pool_test.cpp)
  target_include_directories(blood_pool_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source)
  target_compile_options(blood_pool_test PRIVATE -Wall -Wextra)
  add_test(NAME blood_pool_test COMMAND blood_pool_test)

  # v0.66.0 the screen shake (source/game/screen_shake.h).
  add_executable(screen_shake_test ${TEST_DIR}/screen_shake_test.cpp)
  target_include_directories(screen_shake_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source)
  target_compile_options(screen_shake_test PRIVATE -Wall -Wextra)
  add_test(NAME screen_shake_test COMMAND screen_shake_test)

  # v1.1.0 the physics of solid bodies.
  add_executable(rigid_test ${TEST_DIR}/rigid_test.cpp ${L4D2VITA_ROOT}/source/game/rigid.cpp ${L4D2VITA_ROOT}/source/game/collision.cpp)
  target_include_directories(rigid_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/game ${L4D2VITA_ROOT}/source/shared)
  target_compile_options(rigid_test PRIVATE -Wall -Wextra)
  target_compile_definitions(rigid_test PRIVATE PHYS_MAPS="${L4D2VITA_ROOT}/build/phys")
  add_test(NAME rigid_test COMMAND rigid_test)
  add_executable(rope_test ${TEST_DIR}/rope_test.cpp ${L4D2VITA_ROOT}/source/game/rope.cpp ${L4D2VITA_ROOT}/source/game/collision.cpp)
  target_include_directories(rope_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/game ${L4D2VITA_ROOT}/source/shared)
  target_compile_options(rope_test PRIVATE -Wall -Wextra)
  add_test(NAME rope_test COMMAND rope_test)
  add_executable(prop_physics_test ${TEST_DIR}/prop_physics_test.cpp ${L4D2VITA_ROOT}/source/game/prop_physics.cpp ${L4D2VITA_ROOT}/source/game/rigid.cpp
    ${L4D2VITA_ROOT}/source/game/entities.cpp ${L4D2VITA_ROOT}/source/game/entities_small.cpp ${L4D2VITA_ROOT}/source/game/entities_lamps.cpp
    ${L4D2VITA_ROOT}/source/game/collision.cpp ${L4D2VITA_ROOT}/source/game/movement.cpp)
  target_include_directories(prop_physics_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source ${L4D2VITA_ROOT}/source/game ${L4D2VITA_ROOT}/source/shared)
  target_compile_options(prop_physics_test PRIVATE -Wall -Wextra)
  target_compile_definitions(prop_physics_test PRIVATE PHYS_MAPS="${L4D2VITA_ROOT}/build/phys")
  add_test(NAME prop_physics_test COMMAND prop_physics_test)

  # Collision + movement (source/game) on worlds built through the converter.
  add_executable(movement_test ${TEST_DIR}/movement_test.cpp ${L4D2VITA_ROOT}/source/game/entities.cpp ${L4D2VITA_ROOT}/source/game/entities_small.cpp ${L4D2VITA_ROOT}/source/game/entities_lamps.cpp
    ${L4D2VITA_ROOT}/source/game/collision.cpp ${L4D2VITA_ROOT}/source/game/movement.cpp)
  target_include_directories(movement_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/game)
  target_link_libraries(movement_test PRIVATE l4d2conv_core)
  target_compile_options(movement_test PRIVATE -Wall -Wextra)
  target_compile_definitions(movement_test PRIVATE L4D2_GAME_DIR="${L4D2_GAME_DIR}")
  add_test(NAME movement_test COMMAND movement_test)
  set_tests_properties(movement_test PROPERTIES TIMEOUT 300)

  # Task 17: the survivor's health rules and view effects.
  add_executable(use_search_test ${TEST_DIR}/use_search_test.cpp ${L4D2VITA_ROOT}/source/game/collision.cpp)  # v0.66.0
  target_include_directories(use_search_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/game ${L4D2VITA_ROOT}/source/shared)
  target_link_libraries(use_search_test PRIVATE l4d2conv_core)
  target_compile_options(use_search_test PRIVATE -Wall -Wextra)
  add_test(NAME use_search_test COMMAND use_search_test)
  add_executable(blast_test ${TEST_DIR}/blast_test.cpp)  # v0.66.0
  target_include_directories(blast_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/game ${L4D2VITA_ROOT}/source/shared)
  target_link_libraries(blast_test PRIVATE l4d2conv_core)
  target_compile_options(blast_test PRIVATE -Wall -Wextra)
  add_test(NAME blast_test COMMAND blast_test)
  add_executable(player_test ${TEST_DIR}/player_test.cpp ${L4D2VITA_ROOT}/source/game/player.cpp
    ${L4D2VITA_ROOT}/source/game/ledge.cpp ${L4D2VITA_ROOT}/source/game/navmesh.cpp
    ${L4D2VITA_ROOT}/source/game/flashlight_aim.cpp
    ${L4D2VITA_ROOT}/source/game/collision.cpp ${L4D2VITA_ROOT}/source/game/movement.cpp)
  target_include_directories(player_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/game ${L4D2VITA_ROOT}/source/shared)
  target_link_libraries(player_test PRIVATE l4d2conv_core)
  target_compile_options(player_test PRIVATE -Wall -Wextra)
  add_test(NAME player_test COMMAND player_test)

  # v0.66.3: how a survivor bot finds its way and walks it.
  add_executable(bot_path_test ${TEST_DIR}/bot_path_test.cpp ${L4D2VITA_ROOT}/source/game/infected_way.cpp ${L4D2VITA_ROOT}/source/game/bot_path.cpp ${L4D2VITA_ROOT}/source/game/bot_feet.cpp
    ${L4D2VITA_ROOT}/source/game/navmesh.cpp ${L4D2VITA_ROOT}/source/game/area_state.cpp ${L4D2VITA_ROOT}/source/game/entities.cpp
    ${L4D2VITA_ROOT}/source/game/entities_small.cpp ${L4D2VITA_ROOT}/source/game/entities_lamps.cpp ${L4D2VITA_ROOT}/source/game/collision.cpp ${L4D2VITA_ROOT}/source/game/movement.cpp)
  target_include_directories(bot_path_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/game ${L4D2VITA_ROOT}/source/shared)
  target_link_libraries(bot_path_test PRIVATE l4d2conv_core)
  target_compile_options(bot_path_test PRIVATE -Wall -Wextra)
  add_test(NAME bot_path_test COMMAND bot_path_test)

  # v0.67.0: how many dead infected stay.
  add_executable(body_limit_test ${TEST_DIR}/body_limit_test.cpp)
  target_include_directories(body_limit_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/game)
  target_compile_options(body_limit_test PRIVATE -Wall -Wextra)
  add_test(NAME body_limit_test COMMAND body_limit_test)

  # v0.66.5: the legs of the commons and the Witch, and what a way costs the infected.
  add_executable(zombie_loco_test ${TEST_DIR}/zombie_loco_test.cpp ${L4D2VITA_ROOT}/source/game/zombie_loco.cpp ${L4D2VITA_ROOT}/source/game/infected_way.cpp
    ${L4D2VITA_ROOT}/source/game/bot_path.cpp ${L4D2VITA_ROOT}/source/game/navmesh.cpp ${L4D2VITA_ROOT}/source/game/area_state.cpp
    ${L4D2VITA_ROOT}/source/game/collision.cpp)
  target_include_directories(zombie_loco_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/game ${L4D2VITA_ROOT}/source/shared)
  target_link_libraries(zombie_loco_test PRIVATE l4d2conv_core)
  target_compile_options(zombie_loco_test PRIVATE -Wall -Wextra)
  add_test(NAME zombie_loco_test COMMAND zombie_loco_test)

  # Task 18: the pistol and shove rules.
  add_executable(weapon_test ${TEST_DIR}/weapon_test.cpp ${L4D2VITA_ROOT}/source/game/weapon.cpp)
  target_include_directories(weapon_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/game ${L4D2VITA_ROOT}/source/shared)
  target_link_libraries(weapon_test PRIVATE l4d2conv_core)
  target_compile_options(weapon_test PRIVATE -Wall -Wextra)
  target_compile_definitions(weapon_test PRIVATE L4D2_GAME_DIR="${L4D2_GAME_DIR}")
  add_test(NAME weapon_test COMMAND weapon_test)

  # Task 24: map scripting (entity I/O) on hand-written lumps and c1m1's elevator.
  add_executable(entities_test ${TEST_DIR}/entities_test.cpp ${L4D2VITA_ROOT}/source/game/entities.cpp ${L4D2VITA_ROOT}/source/game/entities_small.cpp ${L4D2VITA_ROOT}/source/game/entities_lamps.cpp
    ${L4D2VITA_ROOT}/source/game/instructor.cpp
    ${L4D2VITA_ROOT}/source/game/locator.cpp
    ${L4D2VITA_ROOT}/source/game/collision.cpp ${L4D2VITA_ROOT}/source/game/movement.cpp)
  target_include_directories(entities_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/game)
  target_link_libraries(entities_test PRIVATE l4d2conv_core)
  target_compile_options(entities_test PRIVATE -Wall -Wextra)
  target_compile_definitions(entities_test PRIVATE L4D2_GAME_DIR="${L4D2_GAME_DIR}" L4D2VITA_ROOT="${L4D2VITA_ROOT}")
  add_test(NAME entities_test COMMAND entities_test)
  set_tests_properties(entities_test PROPERTIES TIMEOUT 300)

  # v0.66.0: its smaller classes (buttons, scenes, what hangs on a prop, box volumes).
  add_executable(entities_small_test ${TEST_DIR}/entities_small_test.cpp ${L4D2VITA_ROOT}/source/game/entities.cpp ${L4D2VITA_ROOT}/source/game/entities_small.cpp ${L4D2VITA_ROOT}/source/game/entities_lamps.cpp
    ${L4D2VITA_ROOT}/source/game/collision.cpp)
  target_include_directories(entities_small_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/game)
  target_link_libraries(entities_small_test PRIVATE l4d2conv_core)
  target_compile_options(entities_small_test PRIVATE -Wall -Wextra)
  target_compile_definitions(entities_small_test PRIVATE L4D2VITA_ROOT="${L4D2VITA_ROOT}")
  add_test(NAME entities_small_test COMMAND entities_small_test)

  # v0.63.0: the game instructor on the game's lessons.
  add_executable(instructor_test ${TEST_DIR}/instructor_test.cpp ${L4D2VITA_ROOT}/source/game/entities.cpp ${L4D2VITA_ROOT}/source/game/entities_small.cpp ${L4D2VITA_ROOT}/source/game/entities_lamps.cpp
    ${L4D2VITA_ROOT}/source/game/instructor.cpp ${L4D2VITA_ROOT}/source/game/locator.cpp ${L4D2VITA_ROOT}/source/game/collision.cpp)
  target_include_directories(instructor_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/game)
  target_link_libraries(instructor_test PRIVATE l4d2conv_core)
  target_compile_options(instructor_test PRIVATE -Wall -Wextra)
  target_compile_definitions(instructor_test PRIVATE L4D2VITA_ROOT="${L4D2VITA_ROOT}")
  add_test(NAME instructor_test COMMAND instructor_test)

  add_executable(props_test ${TEST_DIR}/props_test.cpp)
  target_include_directories(props_test PRIVATE ${TEST_DIR})
  target_link_libraries(props_test PRIVATE l4d2conv_core)
  target_compile_options(props_test PRIVATE -Wall -Wextra)
  target_compile_definitions(props_test PRIVATE L4D2_GAME_DIR="${L4D2_GAME_DIR}")
  add_test(NAME props_test COMMAND props_test)
  set_tests_properties(props_test PROPERTIES TIMEOUT 300)

  add_executable(lightmap_test ${TEST_DIR}/lightmap_test.cpp)
  target_include_directories(lightmap_test PRIVATE ${TEST_DIR})
  target_link_libraries(lightmap_test PRIVATE l4d2conv_core)
  target_compile_options(lightmap_test PRIVATE -Wall -Wextra)
  target_compile_definitions(lightmap_test PRIVATE L4D2_GAME_DIR="${L4D2_GAME_DIR}")
  add_test(NAME lightmap_test COMMAND lightmap_test)
  set_tests_properties(lightmap_test PROPERTIES TIMEOUT 300)

  add_executable(studio_test ${TEST_DIR}/studio_test.cpp)
  target_include_directories(studio_test PRIVATE ${TEST_DIR})
  target_link_libraries(studio_test PRIVATE l4d2conv_core)
  target_compile_options(studio_test PRIVATE -Wall -Wextra)
  target_compile_definitions(studio_test PRIVATE L4D2_GAME_DIR="${L4D2_GAME_DIR}")
  add_test(NAME studio_test COMMAND studio_test)
  set_tests_properties(studio_test PROPERTIES TIMEOUT 300)

  add_executable(chr_test ${TEST_DIR}/chr_test.cpp ${L4D2VITA_ROOT}/source/anim/pose.cpp ${L4D2VITA_ROOT}/source/anim/jiggle.cpp)
  target_include_directories(chr_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/anim)
  target_link_libraries(chr_test PRIVATE l4d2conv_core)
  target_compile_options(chr_test PRIVATE -Wall -Wextra)
  target_compile_definitions(chr_test PRIVATE L4D2_GAME_DIR="${L4D2_GAME_DIR}")
  add_test(NAME chr_test COMMAND chr_test)
  set_tests_properties(chr_test PROPERTIES TIMEOUT 300)

  # v1.1.0 hair, bellies, straps.
  add_executable(jiggle_test ${TEST_DIR}/jiggle_test.cpp ${L4D2VITA_ROOT}/source/anim/pose.cpp ${L4D2VITA_ROOT}/source/anim/jiggle.cpp)
  target_include_directories(jiggle_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/anim)
  target_link_libraries(jiggle_test PRIVATE l4d2conv_core)
  target_compile_options(jiggle_test PRIVATE -Wall -Wextra)
  target_compile_definitions(jiggle_test PRIVATE L4D2_GAME_DIR="${L4D2_GAME_DIR}")
  add_test(NAME jiggle_test COMMAND jiggle_test)

  # v1.0.1 the infected's animations read before they are needed.
  add_executable(read_ahead_test ${TEST_DIR}/read_ahead_test.cpp ${L4D2VITA_ROOT}/source/anim/read_ahead.cpp ${L4D2VITA_ROOT}/source/anim/pose.cpp ${L4D2VITA_ROOT}/source/anim/jiggle.cpp
    ${L4D2VITA_ROOT}/source/anim/animator.cpp ${L4D2VITA_ROOT}/source/game/infected.cpp ${L4D2VITA_ROOT}/source/game/player_zombie.cpp ${L4D2VITA_ROOT}/source/game/rock.cpp ${L4D2VITA_ROOT}/source/game/ragdoll.cpp ${L4D2VITA_ROOT}/source/game/collision.cpp
    ${L4D2VITA_ROOT}/source/game/navmesh.cpp ${L4D2VITA_ROOT}/source/game/bot_path.cpp ${L4D2VITA_ROOT}/source/game/zombie_loco.cpp
    ${L4D2VITA_ROOT}/source/game/infected_way.cpp ${L4D2VITA_ROOT}/source/game/common_mind.cpp ${L4D2VITA_ROOT}/source/game/area_state.cpp ${L4D2VITA_ROOT}/source/game/lurk.cpp)
  target_include_directories(read_ahead_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/anim ${L4D2VITA_ROOT}/source/game)
  target_link_libraries(read_ahead_test PRIVATE l4d2conv_core Threads::Threads)
  target_compile_options(read_ahead_test PRIVATE -Wall -Wextra)
  target_compile_definitions(read_ahead_test PRIVATE L4D2_GAME_DIR="${L4D2_GAME_DIR}" L4D2VITA_SOURCE_DIR="${L4D2VITA_ROOT}/source")
  add_test(NAME read_ahead_test COMMAND read_ahead_test)

  add_executable(infected_test ${TEST_DIR}/infected_test.cpp ${L4D2VITA_ROOT}/source/anim/pose.cpp ${L4D2VITA_ROOT}/source/anim/jiggle.cpp ${L4D2VITA_ROOT}/source/anim/read_ahead.cpp
    ${L4D2VITA_ROOT}/source/anim/animator.cpp ${L4D2VITA_ROOT}/source/game/infected.cpp ${L4D2VITA_ROOT}/source/game/player_zombie.cpp ${L4D2VITA_ROOT}/source/game/rock.cpp ${L4D2VITA_ROOT}/source/game/ragdoll.cpp ${L4D2VITA_ROOT}/source/game/collision.cpp
    ${L4D2VITA_ROOT}/source/game/navmesh.cpp ${L4D2VITA_ROOT}/source/game/bot_path.cpp ${L4D2VITA_ROOT}/source/game/zombie_loco.cpp
    ${L4D2VITA_ROOT}/source/game/infected_way.cpp ${L4D2VITA_ROOT}/source/game/common_mind.cpp ${L4D2VITA_ROOT}/source/game/area_state.cpp ${L4D2VITA_ROOT}/source/game/lurk.cpp)
  target_include_directories(infected_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/anim ${L4D2VITA_ROOT}/source/game)
  find_package(Threads REQUIRED)
  target_link_libraries(infected_test PRIVATE l4d2conv_core Threads::Threads)
  target_compile_options(infected_test PRIVATE -Wall -Wextra)
  target_compile_definitions(infected_test PRIVATE L4D2_GAME_DIR="${L4D2_GAME_DIR}")
  add_test(NAME infected_test COMMAND infected_test)
  set_tests_properties(infected_test PROPERTIES TIMEOUT 300)

  # v0.66.0 the maps' dead bodies
  add_executable(map_body_test ${TEST_DIR}/map_body_test.cpp src/bodies.cpp ${L4D2VITA_ROOT}/source/anim/pose.cpp ${L4D2VITA_ROOT}/source/anim/jiggle.cpp ${L4D2VITA_ROOT}/source/anim/animator.cpp
    ${L4D2VITA_ROOT}/source/game/ragdoll.cpp ${L4D2VITA_ROOT}/source/game/collision.cpp ${L4D2VITA_ROOT}/source/game/entities.cpp ${L4D2VITA_ROOT}/source/game/entities_small.cpp ${L4D2VITA_ROOT}/source/game/entities_lamps.cpp)
  target_include_directories(map_body_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/anim ${L4D2VITA_ROOT}/source/game)
  target_link_libraries(map_body_test PRIVATE l4d2conv_core)
  target_compile_options(map_body_test PRIVATE -Wall -Wextra)
  target_compile_definitions(map_body_test PRIVATE L4D2_GAME_DIR="${L4D2_GAME_DIR}" L4D2VITA_ROOT="${L4D2VITA_ROOT}")
  add_test(NAME map_body_test COMMAND map_body_test)

  # v0.49: infected skins coloured by the GPU, and reading maps without their GPU sections.
  add_executable(tint_test ${TEST_DIR}/tint_test.cpp)
  target_include_directories(tint_test PRIVATE ${TEST_DIR})
  target_link_libraries(tint_test PRIVATE l4d2conv_core)
  target_compile_options(tint_test PRIVATE -Wall -Wextra)
  add_test(NAME tint_test COMMAND tint_test)

  add_executable(vscript_test ${TEST_DIR}/vscript_test.cpp ${L4D2VITA_ROOT}/source/game/vscript.cpp ${L4D2VITA_ROOT}/source/game/entities.cpp ${L4D2VITA_ROOT}/source/game/entities_small.cpp ${L4D2VITA_ROOT}/source/game/entities_lamps.cpp
    ${L4D2VITA_ROOT}/source/game/collision.cpp)
  target_include_directories(vscript_test PRIVATE ${L4D2VITA_ROOT}/source ${L4D2VITA_ROOT}/source/game ${L4D2VITA_ROOT}/source/shared
    ${L4D2VITA_ROOT}/source/platform)
  target_link_libraries(vscript_test PRIVATE squirrel3)
  add_test(NAME vscript_test COMMAND vscript_test)

  # v0.56.1: a diagnostic, not a test: every converted map's game scripts run as the runtime
  # runs them (script_audit <converted data dir> [map ...]).
  add_executable(script_audit ${TEST_DIR}/script_audit.cpp ${L4D2VITA_ROOT}/source/game/vscript.cpp ${L4D2VITA_ROOT}/source/game/entities.cpp ${L4D2VITA_ROOT}/source/game/entities_small.cpp ${L4D2VITA_ROOT}/source/game/entities_lamps.cpp
    ${L4D2VITA_ROOT}/source/game/collision.cpp)
  target_include_directories(script_audit PRIVATE ${L4D2VITA_ROOT}/source ${L4D2VITA_ROOT}/source/game ${L4D2VITA_ROOT}/source/shared
    ${L4D2VITA_ROOT}/source/platform)
  target_link_libraries(script_audit PRIVATE squirrel3)

  # v0.52: env_fade's screen fade.
  add_executable(fade_test ${TEST_DIR}/fade_test.cpp)
  target_include_directories(fade_test PRIVATE ${L4D2VITA_ROOT}/source)
  target_compile_options(fade_test PRIVATE -Wall -Wextra)
  add_test(NAME fade_test COMMAND fade_test)

  add_executable(envmap_test ${TEST_DIR}/envmap_test.cpp)
  target_include_directories(envmap_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/shared)
  target_link_libraries(envmap_test PRIVATE l4d2conv_core)
  target_compile_options(envmap_test PRIVATE -Wall -Wextra)
  add_test(NAME envmap_test COMMAND envmap_test)
  add_executable(vmap_compact_test ${TEST_DIR}/vmap_compact_test.cpp)
  target_include_directories(vmap_compact_test PRIVATE ${TEST_DIR})
  target_compile_options(vmap_compact_test PRIVATE -Wall -Wextra)
  target_compile_definitions(vmap_compact_test PRIVATE L4D2VITA_ROOT="${L4D2VITA_ROOT}")
  target_link_libraries(vmap_compact_test PRIVATE l4d2conv_core)
  add_test(NAME vmap_compact_test COMMAND vmap_compact_test)

  add_executable(particles_test ${TEST_DIR}/particles_test.cpp ${L4D2VITA_ROOT}/source/game/particles.cpp)
  target_include_directories(particles_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/game)
  target_link_libraries(particles_test PRIVATE l4d2conv_core Threads::Threads)
  target_compile_options(particles_test PRIVATE -Wall -Wextra)
  target_compile_definitions(particles_test PRIVATE L4D2_GAME_DIR="${L4D2_GAME_DIR}")
  add_test(NAME particles_test COMMAND particles_test)

  # v0.65.0 footsteps (source/game/footsteps.h), over a small .vsurf made in memory.
  add_executable(footsteps_test ${TEST_DIR}/footsteps_test.cpp ${L4D2VITA_ROOT}/source/game/footsteps.cpp)
  target_include_directories(footsteps_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/game ${L4D2VITA_ROOT}/source/shared)
  target_compile_options(footsteps_test PRIVATE -Wall -Wextra)
  add_test(NAME footsteps_test COMMAND footsteps_test)
  add_executable(sound_test ${TEST_DIR}/sound_test.cpp ${L4D2VITA_ROOT}/source/game/sound.cpp ${L4D2VITA_ROOT}/source/game/soundscape.cpp
                 ${L4D2VITA_ROOT}/source/game/soundmix.cpp ${L4D2VITA_ROOT}/source/game/music.cpp)
  target_include_directories(sound_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/game ${L4D2VITA_ROOT}/source/shared)
  target_link_libraries(sound_test PRIVATE l4d2conv_core)
  target_compile_options(sound_test PRIVATE -Wall -Wextra)
  target_compile_definitions(sound_test PRIVATE L4D2_GAME_DIR="${L4D2_GAME_DIR}")
  add_test(NAME sound_test COMMAND sound_test)
  # v1.0.1 the same by three threads at once, and no lock in source/ that is empty on the Vita.
  add_executable(sound_threads_test ${TEST_DIR}/sound_threads_test.cpp ${L4D2VITA_ROOT}/source/game/sound.cpp ${L4D2VITA_ROOT}/source/game/soundmix.cpp)
  target_include_directories(sound_threads_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/game ${L4D2VITA_ROOT}/source/shared)
  target_link_libraries(sound_threads_test PRIVATE Threads::Threads)
  target_compile_options(sound_threads_test PRIVATE -Wall -Wextra)
  target_compile_definitions(sound_threads_test PRIVATE L4D2VITA_SOURCE_DIR="${L4D2VITA_ROOT}/source")
  add_test(NAME sound_threads_test COMMAND sound_threads_test)

  # v0.66.0 the music's logic (source/game/music.h), with the install's own sound scripts.
  add_executable(music_test ${TEST_DIR}/music_test.cpp ${L4D2VITA_ROOT}/source/game/music.cpp)
  target_include_directories(music_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/game ${L4D2VITA_ROOT}/source/shared)
  target_link_libraries(music_test PRIVATE l4d2conv_core)
  target_compile_options(music_test PRIVATE -Wall -Wextra)
  target_compile_definitions(music_test PRIVATE L4D2_GAME_DIR="${L4D2_GAME_DIR}")
  add_test(NAME music_test COMMAND music_test)

  add_executable(bench_script_test ${TEST_DIR}/bench_script_test.cpp ${L4D2VITA_ROOT}/source/app/bench.cpp)
  target_include_directories(bench_script_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/app)
  target_compile_options(bench_script_test PRIVATE -Wall -Wextra)
  add_test(NAME bench_script_test COMMAND bench_script_test)

  add_executable(menu_test ${TEST_DIR}/menu_test.cpp ${L4D2VITA_ROOT}/source/app/menu.cpp)
  target_include_directories(menu_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/app ${L4D2VITA_ROOT}/source/shared)
  target_compile_options(menu_test PRIVATE -Wall -Wextra)
  target_compile_definitions(menu_test PRIVATE L4D2VITA_ROOT="${L4D2VITA_ROOT}")
  add_test(NAME menu_test COMMAND menu_test)

  # 0.59.0: our multiplayer protocol, with the sanitizers on (its decoders face the network).
  add_executable(net_test ${TEST_DIR}/net_test.cpp ${L4D2VITA_ROOT}/source/net/protocol.cpp ${L4D2VITA_ROOT}/source/net/connection.cpp ${L4D2VITA_ROOT}/source/net/session.cpp ${L4D2VITA_ROOT}/source/net/voice.cpp)
  target_include_directories(net_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/net)
  target_compile_options(net_test PRIVATE -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer)
  target_link_options(net_test PRIVATE -fsanitize=address,undefined)
  add_test(NAME net_test COMMAND net_test)

  # 1.0.1: what goes through the public message servers is sealed.
  # v1.0.6 voice chat: the coder, the messages and the buffer that evens out late packets.
  add_executable(voice_test ${TEST_DIR}/voice_test.cpp ${L4D2VITA_ROOT}/source/net/voice.cpp)
  target_include_directories(voice_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/net)
  target_compile_options(voice_test PRIVATE -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer)
  target_link_options(voice_test PRIVATE -fsanitize=address,undefined)
  add_test(NAME voice_test COMMAND voice_test)
  add_executable(seal_test ${TEST_DIR}/seal_test.cpp ${L4D2VITA_ROOT}/source/net/seal.cpp)
  target_include_directories(seal_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/net)
  target_compile_options(seal_test PRIVATE -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer)
  target_link_options(seal_test PRIVATE -fsanitize=address,undefined)
  add_test(NAME seal_test COMMAND seal_test)

  # 0.67.0: online games: the DHT's client, and hosts and seekers behind home routers. 1.0.1: and the message servers.
  add_executable(online_test ${TEST_DIR}/online_test.cpp ${L4D2VITA_ROOT}/source/net/protocol.cpp ${L4D2VITA_ROOT}/source/net/connection.cpp ${L4D2VITA_ROOT}/source/net/session.cpp ${L4D2VITA_ROOT}/source/net/voice.cpp ${L4D2VITA_ROOT}/source/net/dht.cpp ${L4D2VITA_ROOT}/source/net/online.cpp ${L4D2VITA_ROOT}/source/net/meet.cpp ${L4D2VITA_ROOT}/source/net/quick.cpp ${L4D2VITA_ROOT}/source/net/mqtt.cpp ${L4D2VITA_ROOT}/source/net/seal.cpp)
  target_include_directories(online_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/net)
  target_compile_options(online_test PRIVATE -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer)
  target_link_options(online_test PRIVATE -fsanitize=address,undefined)
  add_test(NAME online_test COMMAND online_test)

  # 0.61.0: the in-game messages: round trips and every truncation / random body rejected.
  add_executable(job_slots_test ${TEST_DIR}/job_slots_test.cpp)
  target_include_directories(job_slots_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/platform)
  target_compile_options(job_slots_test PRIVATE -Wall -Wextra)
  target_link_libraries(job_slots_test PRIVATE Threads::Threads)
  add_test(NAME job_slots_test COMMAND job_slots_test)
  add_executable(aside_test ${TEST_DIR}/aside_test.cpp ${L4D2VITA_ROOT}/source/platform/aside.cpp)
  target_include_directories(aside_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/platform)
  target_compile_options(aside_test PRIVATE -Wall -Wextra)
  target_link_libraries(aside_test PRIVATE Threads::Threads)
  add_test(NAME aside_test COMMAND aside_test)
  add_executable(game_msgs_test ${TEST_DIR}/game_msgs_test.cpp ${L4D2VITA_ROOT}/source/net/game_msgs.cpp ${L4D2VITA_ROOT}/source/net/protocol.cpp)
  target_include_directories(game_msgs_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/net)
  target_compile_options(game_msgs_test PRIVATE -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer)
  target_link_options(game_msgs_test PRIVATE -fsanitize=address,undefined)
  add_test(NAME game_msgs_test COMMAND game_msgs_test)
  # v0.62.5 interpolation of another Vita's survivors and infected (net/interp.h)
  add_executable(interp_test ${TEST_DIR}/interp_test.cpp)
  target_include_directories(interp_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/net)
  target_compile_options(interp_test PRIVATE -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer)
  target_link_options(interp_test PRIVATE -fsanitize=address,undefined)
  add_test(NAME interp_test COMMAND interp_test)
  # v0.66.0 trains on their paths, turning brushes
  add_executable(track_train_test ${TEST_DIR}/track_train_test.cpp)
  target_include_directories(track_train_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/game)
  target_compile_options(track_train_test PRIVATE -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer)
  target_link_options(track_train_test PRIVATE -fsanitize=address,undefined)
  add_test(NAME track_train_test COMMAND track_train_test)

  add_executable(mob_areas_test ${TEST_DIR}/mob_areas_test.cpp ${L4D2VITA_ROOT}/source/game/mob_areas.cpp ${L4D2VITA_ROOT}/source/game/area_state.cpp
    ${L4D2VITA_ROOT}/source/game/wanderers.cpp ${L4D2VITA_ROOT}/source/game/navmesh.cpp)
  target_include_directories(mob_areas_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/game ${L4D2VITA_ROOT}/source/shared)
  target_link_libraries(mob_areas_test PRIVATE l4d2conv_core)
  target_compile_options(mob_areas_test PRIVATE -Wall -Wextra)
  add_test(NAME mob_areas_test COMMAND mob_areas_test)

  # v1.0.6 the special infected between their attacks (game/lurk.h)
  add_executable(lurk_test ${TEST_DIR}/lurk_test.cpp ${L4D2VITA_ROOT}/source/game/lurk.cpp ${L4D2VITA_ROOT}/source/game/area_state.cpp ${L4D2VITA_ROOT}/source/game/navmesh.cpp)
  target_include_directories(lurk_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/game ${L4D2VITA_ROOT}/source/shared)
  target_link_libraries(lurk_test PRIVATE l4d2conv_core)
  target_compile_options(lurk_test PRIVATE -Wall -Wextra)
  add_test(NAME lurk_test COMMAND lurk_test)

  # v0.66.0 the way along a map (game/navmesh.h: goal, flow, route, attribute volumes)
  add_executable(handover_test ${TEST_DIR}/handover_test.cpp ${L4D2VITA_ROOT}/source/game/handover.cpp ${L4D2VITA_ROOT}/source/game/navmesh.cpp ${L4D2VITA_ROOT}/source/game/area_state.cpp)
  target_include_directories(handover_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/game ${L4D2VITA_ROOT}/source/shared)
  target_link_libraries(handover_test PRIVATE l4d2conv_core)
  target_compile_options(handover_test PRIVATE -Wall -Wextra)
  add_test(NAME handover_test COMMAND handover_test)
  add_executable(pill_change_test ${TEST_DIR}/pill_change_test.cpp ${L4D2VITA_ROOT}/source/game/pill_change.cpp ${L4D2VITA_ROOT}/source/game/mutation.cpp
                                  ${L4D2VITA_ROOT}/source/game/navmesh.cpp ${L4D2VITA_ROOT}/source/game/area_state.cpp)
  target_include_directories(pill_change_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/game ${L4D2VITA_ROOT}/source/shared)
  target_link_libraries(pill_change_test PRIVATE l4d2conv_core)
  target_compile_options(pill_change_test PRIVATE -Wall -Wextra)
  add_test(NAME pill_change_test COMMAND pill_change_test)
  add_executable(nav_flow_test ${TEST_DIR}/nav_flow_test.cpp ${L4D2VITA_ROOT}/source/game/navmesh.cpp ${L4D2VITA_ROOT}/source/game/area_state.cpp)
  target_include_directories(nav_flow_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/game ${L4D2VITA_ROOT}/source/shared)
  target_link_libraries(nav_flow_test PRIVATE l4d2conv_core)
  target_compile_options(nav_flow_test PRIVATE -Wall -Wextra)
  add_test(NAME nav_flow_test COMMAND nav_flow_test)

  # v0.62.8: which item spawns a round uses.
  add_executable(item_placement_test ${TEST_DIR}/item_placement_test.cpp ${L4D2VITA_ROOT}/source/game/item_placement.cpp ${L4D2VITA_ROOT}/source/game/navmesh.cpp)
  target_include_directories(item_placement_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/game ${L4D2VITA_ROOT}/source/shared)
  target_compile_options(item_placement_test PRIVATE -Wall -Wextra)
  add_test(NAME item_placement_test COMMAND item_placement_test)

  add_executable(director_test ${TEST_DIR}/director_test.cpp ${L4D2VITA_ROOT}/source/game/director.cpp ${L4D2VITA_ROOT}/source/game/wanderers.cpp ${L4D2VITA_ROOT}/source/game/director_scripts.cpp ${L4D2VITA_ROOT}/source/game/navmesh.cpp
    ${L4D2VITA_ROOT}/source/game/area_state.cpp ${L4D2VITA_ROOT}/source/game/mob_areas.cpp)
  target_include_directories(director_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/game ${L4D2VITA_ROOT}/source/shared)
  target_compile_options(director_test PRIVATE -Wall -Wextra)
  target_compile_definitions(director_test PRIVATE L4D2VITA_ROOT="${L4D2VITA_ROOT}")
  add_test(NAME director_test COMMAND director_test)
  # v0.60.0: the finale's stats crawl and func_timescale.
  add_executable(campaign_stats_test ${TEST_DIR}/campaign_stats_test.cpp ${L4D2VITA_ROOT}/source/game/campaign_stats.cpp)
  target_include_directories(campaign_stats_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/game ${L4D2VITA_ROOT}/source/shared)
  target_compile_options(campaign_stats_test PRIVATE -Wall -Wextra -fsanitize=address,undefined)
  target_link_options(campaign_stats_test PRIVATE -fsanitize=address,undefined)
  add_test(NAME campaign_stats_test COMMAND campaign_stats_test)
  # v0.44: the weapon and item catalog on the game's own weapon scripts.
  # v1.1.0 a melee weapon's swing, the blood on the picture
  add_executable(melee_swing_test ${TEST_DIR}/melee_swing_test.cpp)
  target_include_directories(melee_swing_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/game)
  target_compile_options(melee_swing_test PRIVATE -Wall -Wextra)
  add_test(NAME melee_swing_test COMMAND melee_swing_test)
  add_executable(items_test ${TEST_DIR}/items_test.cpp ${L4D2VITA_ROOT}/source/game/items.cpp ${L4D2VITA_ROOT}/source/game/weapon.cpp ${L4D2VITA_ROOT}/source/game/inferno.cpp)
  target_include_directories(items_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/game ${L4D2VITA_ROOT}/source/shared)
  target_link_libraries(items_test PRIVATE l4d2conv_core)
  target_compile_options(items_test PRIVATE -Wall -Wextra)
  target_compile_definitions(items_test PRIVATE L4D2_GAME_DIR="${L4D2_GAME_DIR}")
  add_test(NAME items_test COMMAND items_test)

  # v0.66.4: lamps that change, their file and the glows over lamps.
  add_executable(lamp_test ${TEST_DIR}/lamp_test.cpp)
  target_include_directories(lamp_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/game ${L4D2VITA_ROOT}/source/render ${L4D2VITA_ROOT}/source/shared)
  target_link_libraries(lamp_test PRIVATE l4d2conv_core)
  target_compile_options(lamp_test PRIVATE -Wall -Wextra)
  add_test(NAME lamp_test COMMAND lamp_test)

  # v1.1.0: the modes' rules and the game's panel layouts.
  foreach(rule res_layout survival_goals scavenge_round versus_round player_zombie)
    add_executable(${rule}_test ${TEST_DIR}/${rule}_test.cpp ${L4D2VITA_ROOT}/source/game/${rule}.cpp)
    target_include_directories(${rule}_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/game ${L4D2VITA_ROOT}/source/shared)
    target_compile_options(${rule}_test PRIVATE -Wall -Wextra)
    add_test(NAME ${rule}_test COMMAND ${rule}_test)
  endforeach()
  # v1.0.3: the marks that say where a hit came from.
  add_executable(hit_marks_test ${TEST_DIR}/hit_marks_test.cpp ${L4D2VITA_ROOT}/source/game/hit_marks.cpp)
  target_include_directories(hit_marks_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/game)
  target_compile_options(hit_marks_test PRIVATE -Wall -Wextra)
  add_test(NAME hit_marks_test COMMAND hit_marks_test)
  add_executable(spectator_test ${TEST_DIR}/spectator_test.cpp ${L4D2VITA_ROOT}/source/game/spectator.cpp
    ${L4D2VITA_ROOT}/source/game/collision.cpp)
  target_include_directories(spectator_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/game ${L4D2VITA_ROOT}/source/shared)
  target_link_libraries(spectator_test PRIVATE l4d2conv_core)
  target_compile_options(spectator_test PRIVATE -Wall -Wextra)
  add_test(NAME spectator_test COMMAND spectator_test)

  # v1.0.6: what walking does to the eye and to the weapon in the hands.
  add_executable(view_motion_test ${TEST_DIR}/view_motion_test.cpp)
  target_include_directories(view_motion_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/game)
  target_compile_options(view_motion_test PRIVATE -Wall -Wextra)
  add_test(NAME view_motion_test COMMAND view_motion_test)
  # v1.0.6: what is carried: where it is taken, how it flies and lies.
  add_executable(vchr_shell_test ${TEST_DIR}/vchr_shell_test.cpp)
  target_include_directories(vchr_shell_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/shared)
  target_compile_options(vchr_shell_test PRIVATE -Wall -Wextra)
  add_test(NAME vchr_shell_test COMMAND vchr_shell_test)

  add_executable(survivor_glow_test ${TEST_DIR}/survivor_glow_test.cpp)
  target_include_directories(survivor_glow_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/game)
  target_compile_options(survivor_glow_test PRIVATE -Wall -Wextra)
  add_test(NAME survivor_glow_test COMMAND survivor_glow_test)

  add_executable(carry_test ${TEST_DIR}/carry_test.cpp ${L4D2VITA_ROOT}/source/game/collision.cpp)
  target_include_directories(carry_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/game ${L4D2VITA_ROOT}/source/shared)
  target_link_libraries(carry_test PRIVATE l4d2conv_core)
  target_compile_options(carry_test PRIVATE -Wall -Wextra)
  add_test(NAME carry_test COMMAND carry_test)
  # v1.0.6: the Tank's rock.
  add_executable(rock_test ${TEST_DIR}/rock_test.cpp ${L4D2VITA_ROOT}/source/game/rock.cpp ${L4D2VITA_ROOT}/source/game/collision.cpp)
  target_include_directories(rock_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/game ${L4D2VITA_ROOT}/source/shared)
  target_link_libraries(rock_test PRIVATE l4d2conv_core)
  target_compile_options(rock_test PRIVATE -Wall -Wextra)
  add_test(NAME rock_test COMMAND rock_test)
  # v1.0.6: how the dead come back: the rescue closets.
  add_executable(rescue_test ${TEST_DIR}/rescue_test.cpp ${L4D2VITA_ROOT}/source/game/rescue.cpp ${L4D2VITA_ROOT}/source/game/area_state.cpp
    ${L4D2VITA_ROOT}/source/game/navmesh.cpp ${L4D2VITA_ROOT}/source/game/collision.cpp)
  target_include_directories(rescue_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/game ${L4D2VITA_ROOT}/source/shared)
  target_link_libraries(rescue_test PRIVATE l4d2conv_core)
  target_compile_options(rescue_test PRIVATE -Wall -Wextra)
  add_test(NAME rescue_test COMMAND rescue_test)
  # v0.66.2: the Spitter's spit in the air, and its acid on a map's floor.
  add_executable(spit_test ${TEST_DIR}/spit_test.cpp ${L4D2VITA_ROOT}/source/game/spit.cpp ${L4D2VITA_ROOT}/source/game/inferno.cpp
    ${L4D2VITA_ROOT}/source/game/navmesh.cpp ${L4D2VITA_ROOT}/source/game/collision.cpp)
  target_include_directories(spit_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/game ${L4D2VITA_ROOT}/source/shared)
  target_link_libraries(spit_test PRIVATE l4d2conv_core)
  target_compile_options(spit_test PRIVATE -Wall -Wextra)
  add_test(NAME spit_test COMMAND spit_test)
  add_executable(survivor_bot_test ${TEST_DIR}/survivor_bot_test.cpp ${TEST_DIR}/survivor_legs_test.cpp ${TEST_DIR}/survivor_brain_test.cpp
    ${L4D2VITA_ROOT}/source/game/survivor_bot.cpp ${L4D2VITA_ROOT}/source/game/survivor_legs.cpp ${L4D2VITA_ROOT}/source/game/survivor_brain.cpp
    ${L4D2VITA_ROOT}/source/game/retreat.cpp ${L4D2VITA_ROOT}/source/game/navmesh.cpp ${L4D2VITA_ROOT}/source/game/weapon.cpp)
  target_include_directories(survivor_bot_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/game ${L4D2VITA_ROOT}/source/shared)
  target_link_libraries(survivor_bot_test PRIVATE l4d2conv_core)
  target_compile_options(survivor_bot_test PRIVATE -Wall -Wextra)
  add_test(NAME survivor_bot_test COMMAND survivor_bot_test)
  # v0.43: the response system on the game's own talker files.
  add_executable(talker_test ${TEST_DIR}/talker_test.cpp ${L4D2VITA_ROOT}/source/game/talker.cpp ${L4D2VITA_ROOT}/source/game/expresser.cpp
                 ${L4D2VITA_ROOT}/source/game/map_notes.cpp)
  target_include_directories(talker_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/game)
  target_link_libraries(talker_test PRIVATE l4d2conv_core)
  target_compile_options(talker_test PRIVATE -Wall -Wextra)
  target_compile_definitions(talker_test PRIVATE L4D2_GAME_DIR="${L4D2_GAME_DIR}")
  add_test(NAME talker_test COMMAND talker_test)
  add_executable(face_test ${TEST_DIR}/face_test.cpp ${L4D2VITA_ROOT}/source/game/face.cpp)
  target_include_directories(face_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/game)
  target_link_libraries(face_test PRIVATE l4d2conv_core)
  target_compile_options(face_test PRIVATE -Wall -Wextra)
  target_compile_definitions(face_test PRIVATE L4D2_GAME_DIR="${L4D2_GAME_DIR}")
  add_test(NAME face_test COMMAND face_test)
  add_executable(population_test ${TEST_DIR}/population_test.cpp ${L4D2VITA_ROOT}/source/game/population.cpp)
  target_include_directories(population_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/game)
  target_link_libraries(population_test PRIVATE l4d2conv_core)
  target_compile_options(population_test PRIVATE -Wall -Wextra)
  target_compile_definitions(population_test PRIVATE L4D2_GAME_DIR="${L4D2_GAME_DIR}")
  add_test(NAME population_test COMMAND population_test)
  add_executable(cutouts_test ${TEST_DIR}/cutouts_test.cpp ${L4D2VITA_ROOT}/source/game/cutouts.cpp)
  target_include_directories(cutouts_test PRIVATE ${TEST_DIR} ${L4D2VITA_ROOT}/source/game)
  target_link_libraries(cutouts_test PRIVATE l4d2conv_core)
  target_compile_options(cutouts_test PRIVATE -Wall -Wextra)
  target_compile_definitions(cutouts_test PRIVATE L4D2_GAME_DIR="${L4D2_GAME_DIR}")
  add_test(NAME cutouts_test COMMAND cutouts_test)

  # The shared runtime-format headers must also compile for the Vita (same layout asserts).
  find_program(VITA_CXX arm-vita-eabi-g++ HINTS "$ENV{VITASDK}/bin" "$ENV{HOME}/vitasdk/bin")
  if(VITA_CXX)
    add_test(NAME shared_headers_vita_compile
      COMMAND ${VITA_CXX} -std=c++17 -O2 -Wall -Wextra -Werror -fno-exceptions -fno-rtti
              -I${L4D2VITA_ROOT}/source/shared -c ${L4D2VITA_ROOT}/tests/vita/format_check.cpp
              -o ${CMAKE_CURRENT_BINARY_DIR}/format_check_vita.o)
  else()
    message(STATUS "arm-vita-eabi-g++ not found: skipping shared_headers_vita_compile")
  endif()

  # Converter end to end on the synthetic install that assets_test writes
  # (gamefs_addons_order_and_listing).
  set_tests_properties(assets_test PROPERTIES FIXTURES_SETUP addon_game)
  add_test(NAME convert_cli_addons
    COMMAND l4d2vita-convert --game ${CMAKE_CURRENT_BINARY_DIR}/addon_game --out ${CMAKE_CURRENT_BINARY_DIR}/convert_out)
  set_tests_properties(convert_cli_addons PROPERTIES FIXTURES_REQUIRED addon_game
    PASS_REGULAR_EXPRESSION "mounts: 6 \\(3 add-ons enabled\\)\ncopy +14 files\ndecrypt +1 files\npending +1 files\nexcluded +0 files\nunhandled +0 files")

  # CLI smoke test: must run and exit 0 on the fixture.
  add_test(NAME vmfinfo_cli_fixture
    COMMAND vmfinfo ${L4D2VITA_ROOT}/tests/data/cube.vmf --bbox -10,-10,-10,200,200,200 --materials)
  set_tests_properties(vmfinfo_cli_fixture PROPERTIES
    PASS_REGULAR_EXPRESSION "solids +1 +\\(world:1\\)")
endif()

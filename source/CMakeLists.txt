# Copyright (C) 2026 UKO_Productions
# SPDX-License-Identifier: GPL-3.0-or-later

# L4D2 Vita environment viewer (Vita build). Requires tools/vita-deps/build_vita_deps.sh.
#
#   cmake -S source -B build/vita && cmake --build build/vita -j
#   -> build/vita/l4d2vita.vpk
cmake_minimum_required(VERSION 3.16)
if(NOT DEFINED ENV{VITASDK})
  set(ENV{VITASDK} "$ENV{HOME}/vitasdk")
endif()
if(NOT DEFINED CMAKE_TOOLCHAIN_FILE)
  set(CMAKE_TOOLCHAIN_FILE "$ENV{VITASDK}/share/vita.toolchain.cmake" CACHE PATH "toolchain file")
endif()
project(l4d2vita C CXX)
include("$ENV{VITASDK}/share/vita.cmake" REQUIRED)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

set(VITA_APP_NAME "Left 4 Dead 2 Vita")
set(VITA_TITLEID  "LFDV00010")
set(VITA_VERSION  "01.00")

get_filename_component(REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
set(VITA_PREFIX "${REPO_ROOT}/third_party/vita-prefix")
if(NOT EXISTS "${VITA_PREFIX}/lib/libvitaGL.a")
  message(FATAL_ERROR "vitaGL not built: run tools/vita-deps/build_vita_deps.sh")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 17)

add_executable(l4d2vita
  app/main.cpp
  platform/log.cpp
  platform/mutex.cpp
  platform/aside.cpp
  platform/jobs.cpp
  platform/heap_trace.cpp
  platform/input.cpp
  platform/input_common.cpp
  platform/file.cpp
  platform/user.cpp
  platform/audio.cpp
  platform/microphone.cpp
  render/debug_draw.cpp
  render/hud_draw.cpp
  render/shader_cache.cpp
  render/post_effect.cpp
  render/world_renderer.cpp
  render/water_renderer.cpp
  render/particle_renderer.cpp
  render/draw_test.cpp
  render/pixel_vis.cpp
  render/fill_test.cpp
  render/decals.cpp
  render/team_marks.cpp
  render/rope_renderer.cpp
  render/texture_cache.cpp
  render/sky_renderer.cpp
  render/character_renderer.cpp
  render/model_light.cpp
  anim/pose.cpp
  anim/jiggle.cpp
  anim/animator.cpp
  anim/read_ahead.cpp
  game/director.cpp
  game/director_scripts.cpp
  game/campaign_stats.cpp
  game/talker.cpp
  game/map_notes.cpp
  game/expresser.cpp
  game/face.cpp
  game/vscript.cpp
  game/population.cpp
  game/cutouts.cpp
  game/wanderers.cpp
  game/item_placement.cpp
  game/items.cpp
  game/survivor_bot.cpp
  game/survivor_legs.cpp
  game/bot_path.cpp
  game/zombie_loco.cpp
  game/infected_way.cpp
  game/lurk.cpp
  game/common_mind.cpp
  game/bot_feet.cpp
  game/survivor_brain.cpp
  game/retreat.cpp
  game/hit_marks.cpp
  game/spectator.cpp
  game/inferno.cpp
  game/rock.cpp
  game/rigid.cpp
  game/rope.cpp
  game/prop_physics.cpp
  app/physics_feed.cpp
  app/rope_feed.cpp
  game/rescue.cpp
  game/handover.cpp
  game/pill_change.cpp
  game/mutation.cpp
  game/spit.cpp
  game/infected.cpp
  game/ragdoll.cpp
  game/particles.cpp
  game/sound.cpp
  game/soundscape.cpp
  game/music.cpp
  game/soundmix.cpp
  game/footsteps.cpp
  game/navmesh.cpp
  game/mob_areas.cpp
  game/area_state.cpp
  app/bench.cpp
  app/infected_crowd.cpp
  app/infected_rocks.cpp
  app/closets.cpp
  app/spawning.cpp
  app/prop_anims.cpp
  app/map_bodies.cpp
  app/team_glow.cpp
  app/pickups.cpp
  app/survivor_bots.cpp
  app/survivor_minds.cpp
  app/hint_feed.cpp
  app/talk_feed.cpp
  app/hint_draw.cpp
  app/game_music.cpp
  app/viewmodel.cpp
  app/voice_chat.cpp
  app/health_panel.cpp
  app/game_feed.cpp
  app/menu.cpp
  app/menu_draw.cpp
  app/end_screens.cpp
  app/scavenge_hud.cpp
  app/res_panel.cpp
  app/round_play.cpp
  app/score_table.cpp
  app/play_infected.cpp
  game/res_layout.cpp
  game/survival_goals.cpp
  game/scavenge_round.cpp
  game/versus_round.cpp
    game/player_zombie.cpp
  app/multiplayer.cpp
  app/net_game.cpp
  platform/message.cpp
  platform/text_input.cpp
  platform/menu_video.cpp
  game/collision.cpp
  game/movement.cpp
  game/player.cpp
  game/ledge.cpp
  game/flashlight_aim.cpp
  game/entities.cpp
  game/entities_small.cpp
  game/entities_lamps.cpp
  render/lamp_light.cpp
  render/exposure_meter.cpp
  app/lamp_glows.cpp
  game/weapon.cpp
  game/instructor.cpp
  game/locator.cpp
  net/protocol.cpp
  net/connection.cpp
  net/session.cpp
  net/dht.cpp
  net/online.cpp
  net/meet.cpp
  net/quick.cpp
  net/mqtt.cpp
  net/seal.cpp
  net/voice.cpp
  net/game_msgs.cpp
  net/socket_vita.cpp
)
# v0.52: the script VM (Squirrel 3.0.5, MIT).
file(GLOB SQUIRREL_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/../third_party/squirrel3/squirrel/*.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../third_party/squirrel3/sqstdlib/*.cpp)
add_library(squirrel3 STATIC ${SQUIRREL_SOURCES})
target_include_directories(squirrel3 PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/../third_party/squirrel3/include)
target_compile_options(squirrel3 PRIVATE -w -O2 -mtune=cortex-a9 -mfpu=neon -fno-exceptions -fno-rtti)
target_include_directories(l4d2vita PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../third_party/squirrel3/include)
target_include_directories(l4d2vita PRIVATE ${VITA_PREFIX}/include ${CMAKE_CURRENT_SOURCE_DIR}/shared ${CMAKE_CURRENT_SOURCE_DIR}/anim ${CMAKE_CURRENT_SOURCE_DIR}/game)
target_link_directories(l4d2vita PRIVATE ${VITA_PREFIX}/lib)
target_compile_options(l4d2vita PRIVATE -Wall -Wextra -O2 -mtune=cortex-a9 -mfpu=neon
  $<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions -fno-rtti>)
# v1.0.0 the test display (frame rate and more) and the test keys: for test builds only, never in a release.
option(L4D2VITA_TEST_DISPLAY "SELECT shows the test display, and SELECT with other buttons are test keys" OFF)
if(L4D2VITA_TEST_DISPLAY)
  target_compile_definitions(l4d2vita PRIVATE L4D2VITA_TEST_DISPLAY)
endif()
target_link_libraries(l4d2vita
  squirrel3 vitaGL vitashark SceShaccCgExt mathneon taihen_stub SceShaccCg_stub SceKernelDmacMgr_stub
  SceGxm_stub SceDisplay_stub SceCtrl_stub SceTouch_stub SceAppMgr_stub SceCommonDialog_stub SceLibKernel_stub
  SceSysmodule_stub SceIofilemgr_stub ScePower_stub SceAudio_stub SceAudioIn_stub SceAppUtil_stub
  # 0.59.2: the menu's background video (platform/menu_video.cpp).
  SceAvPlayer_stub
  # 0.59.0: multiplayer (source/net). Weak, so the game starts even where they never load.
  SceNet_stub_weak SceNetCtl_stub_weak ScePspnetAdhoc_stub_weak
  stdc++ m c)
# v0.54.5: heap diagnostics (platform/heap_trace.cpp): the allocation entry points and newlib's
# heap growth go through wrappers that record who asked; nothing is allocated differently.
target_link_options(l4d2vita PRIVATE -Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc,--wrap=memalign,--wrap=_Znwj,--wrap=_Znaj,--wrap=_sbrk_r)

# vita-elf-create appends about 3.3 KB of module data after the code segment and fails with
# "segment 1 overlaps" when the data segment starts closer than that. The SDK's default linker
# script starts data at the next 64 KB boundary after the code, so the gap depends on where the
# code happens to end (0.25.0 left 2,208 bytes). Link with the SDK's own default script, taken
# from the linker at configure time, plus an 8 KB gap before that alignment. [Ours]
execute_process(COMMAND ${CMAKE_C_COMPILER} -Wl,-q -Wl,--verbose -x c /dev/null -nostdlib -o /dev/null
                OUTPUT_VARIABLE _ld_verbose ERROR_QUIET)
set(_sep "==================================================")
string(FIND "${_ld_verbose}" "${_sep}" _a)
string(FIND "${_ld_verbose}" "${_sep}" _b REVERSE)
set(_align ". = DATA_SEGMENT_ALIGN (0x10000, 0x10000);")
if(_a GREATER -1 AND _b GREATER _a)
  string(LENGTH "${_sep}" _n)
  math(EXPR _start "${_a} + ${_n}")
  math(EXPR _len "${_b} - ${_start}")
  string(SUBSTRING "${_ld_verbose}" ${_start} ${_len} _script)
  string(FIND "${_script}" "${_align}" _has)
endif()
if(DEFINED _has AND _has GREATER -1)
  string(REPLACE "${_align}" ". = . + 0x2000;\n  ${_align}" _script "${_script}")
  file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/l4d2vita.ld "${_script}")
  target_link_options(l4d2vita PRIVATE -T${CMAKE_CURRENT_BINARY_DIR}/l4d2vita.ld)
  set_property(TARGET l4d2vita APPEND PROPERTY LINK_DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/l4d2vita.ld)
else()
  message(WARNING "default linker script not found: linking without the data-segment gap")
endif()

vita_create_self(eboot.bin l4d2vita)
# The app without its pictures (icon, boot image, LiveArea, loading screen): they are the game's, so `appconv`
# (tools/l4d2conv) adds them from the user's own copy of it and writes the VPK to install. The converter does that for
# players. The LiveArea has no gate: tapping the logo (frame1.png) starts the game.
vita_create_vpk(l4d2vita.vpk ${VITA_TITLEID} eboot.bin VERSION ${VITA_VERSION} NAME ${VITA_APP_NAME}
  FILE ${REPO_ROOT}/sce_sys/livearea/contents/template.xml sce_sys/livearea/contents/template.xml)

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

set(VITA_APP_NAME "L4D2 Vita Viewer")
set(VITA_TITLEID  "LFDV00010")
set(VITA_VERSION  "00.91")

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
  platform/jobs.cpp
  platform/input.cpp
  platform/input_common.cpp
  platform/file.cpp
  render/debug_draw.cpp
  render/world_renderer.cpp
  render/texture_cache.cpp
  render/sky_renderer.cpp
  render/character_renderer.cpp
  anim/pose.cpp
  anim/animator.cpp
  game/infected.cpp
  game/navmesh.cpp
  app/bench.cpp
  app/infected_crowd.cpp
  game/collision.cpp
  game/movement.cpp
  game/player.cpp
)
target_include_directories(l4d2vita PRIVATE ${VITA_PREFIX}/include ${CMAKE_CURRENT_SOURCE_DIR}/shared ${CMAKE_CURRENT_SOURCE_DIR}/anim ${CMAKE_CURRENT_SOURCE_DIR}/game)
target_link_directories(l4d2vita PRIVATE ${VITA_PREFIX}/lib)
target_compile_options(l4d2vita PRIVATE -Wall -Wextra -O2 -mtune=cortex-a9 -mfpu=neon
  $<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions -fno-rtti>)
target_link_libraries(l4d2vita
  vitaGL vitashark SceShaccCgExt mathneon taihen_stub SceShaccCg_stub SceKernelDmacMgr_stub
  SceGxm_stub SceDisplay_stub SceCtrl_stub SceAppMgr_stub SceCommonDialog_stub SceLibKernel_stub
  SceSysmodule_stub SceIofilemgr_stub ScePower_stub stdc++ m c)

vita_create_self(eboot.bin l4d2vita)
vita_create_vpk(l4d2vita.vpk ${VITA_TITLEID} eboot.bin VERSION ${VITA_VERSION} NAME ${VITA_APP_NAME})

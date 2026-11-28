# vitaGL smoke test. Requires tools/vita-deps/build_vita_deps.sh to have been run.
#   cmake -S tests/vita/smoketest -B build/smoketest && cmake --build build/smoketest
cmake_minimum_required(VERSION 3.16)
if(NOT DEFINED ENV{VITASDK})
  set(ENV{VITASDK} "$ENV{HOME}/vitasdk")
endif()
if(NOT DEFINED CMAKE_TOOLCHAIN_FILE)
  set(CMAKE_TOOLCHAIN_FILE "$ENV{VITASDK}/share/vita.toolchain.cmake" CACHE PATH "toolchain file")
endif()
project(vitagl_smoketest C)
include("$ENV{VITASDK}/share/vita.cmake" REQUIRED)

get_filename_component(VITA_PREFIX "${CMAKE_CURRENT_SOURCE_DIR}/../../../third_party/vita-prefix" ABSOLUTE)
set(VITA_APP_NAME "L4D2Vita vitaGL smoke")
set(VITA_TITLEID "LFDV00001")
set(VITA_VERSION "01.00")
set(CMAKE_C_STANDARD 17)

add_executable(vitagl_smoketest main.c)
target_include_directories(vitagl_smoketest PRIVATE ${VITA_PREFIX}/include)
target_link_directories(vitagl_smoketest PRIVATE ${VITA_PREFIX}/lib)
target_link_libraries(vitagl_smoketest
  vitaGL vitashark SceShaccCgExt mathneon taihen_stub SceShaccCg_stub SceKernelDmacMgr_stub
  SceGxm_stub SceDisplay_stub SceCtrl_stub SceAppMgr_stub SceCommonDialog_stub SceLibKernel_stub
  SceSysmodule_stub SceIofilemgr_stub stdc++ m c)

vita_create_self(eboot.bin vitagl_smoketest)
vita_create_vpk(vitagl_smoketest.vpk ${VITA_TITLEID} eboot.bin VERSION ${VITA_VERSION} NAME ${VITA_APP_NAME})

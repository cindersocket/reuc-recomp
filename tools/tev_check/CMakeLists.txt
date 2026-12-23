# PS Vita only, built on its own: cmake -S tools/tev_check -B build-tev-check -G Ninja -DCMAKE_TOOLCHAIN_FILE=$VITASDK/share/vita.toolchain.cmake
cmake_minimum_required(VERSION 3.20)
project(tev_check CXX)
include("$ENV{VITASDK}/share/vita.cmake" REQUIRED)
set(UC ${CMAKE_CURRENT_SOURCE_DIR}/../..)
add_executable(tev_check main.cpp ${UC}/renderer/tev_cg.cpp)
target_compile_features(tev_check PRIVATE cxx_std_20)
target_compile_options(tev_check PRIVATE -O2 -Wall)
target_include_directories(tev_check PRIVATE ${UC}/renderer)
target_link_options(tev_check PRIVATE -Wl,-q -Wl,--wrap=shark_init)
target_link_libraries(tev_check PRIVATE vitaGL vitashark SceShaccCgExt mathneon taihen_stub SceShaccCg_stub SceDisplay_stub SceCtrl_stub SceSysmodule_stub SceGxm_stub SceCommonDialog_stub
  SceAppMgr_stub SceAppUtil_stub ScePower_stub SceKernelDmacMgr_stub SceIofilemgr_stub SceLibKernel_stub stdc++ pthread m)
vita_create_self(eboot.bin tev_check UNSAFE)
vita_create_vpk(tev-check.vpk UCTC00001 eboot.bin VERSION 01.00 NAME "TEV Check")

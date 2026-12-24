# PS Vita only, built on its own: cmake -S tools/frame_view -B build-frame-view -G Ninja -DCMAKE_TOOLCHAIN_FILE=$VITASDK/share/vita.toolchain.cmake
cmake_minimum_required(VERSION 3.20)
project(frame_view CXX)
include("$ENV{VITASDK}/share/vita.cmake" REQUIRED)
set(UC ${CMAKE_CURRENT_SOURCE_DIR}/../..)
include(${UC}/cmake/nlohmann_json.cmake)
set(GX gx_command gx_vertices gx_textures gx_transforms gx_materials texture_replacement)   # the command reader, for stream files
list(TRANSFORM GX REPLACE "(.+)" "${UC}/renderer/\\1.cpp")
add_executable(frame_view main.cpp ${UC}/renderer/vita_gl.cpp ${UC}/renderer/tev_cg.cpp ${GX})
target_compile_definitions(frame_view PRIVATE UC_GX_STREAM=1)
target_compile_features(frame_view PRIVATE cxx_std_20)
target_compile_options(frame_view PRIVATE -O2 -mthumb -ffp-contract=off -Wall -Wno-misleading-indentation -Wno-psabi "SHELL:-iquote ${UC}/runtime")   # not -I: runtime/sched.h is not the system header
target_include_directories(frame_view PRIVATE ${UC}/renderer ${UC}/common)
target_link_options(frame_view PRIVATE -Wl,-q -Wl,--wrap=shark_init -Wl,--wrap=sceGxmCreateRenderTarget)
target_link_libraries(frame_view PRIVATE nlohmann_json::nlohmann_json vitaGL vitashark SceShaccCgExt mathneon taihen_stub SceShaccCg_stub SceDisplay_stub SceCtrl_stub SceSysmodule_stub SceGxm_stub SceCommonDialog_stub
  SceAppMgr_stub SceAppUtil_stub ScePower_stub SceKernelDmacMgr_stub SceIofilemgr_stub SceLibKernel_stub stdc++ pthread m)
vita_create_self(eboot.bin frame_view UNSAFE)
set(VITA_MKSFOEX_FLAGS "${VITA_MKSFOEX_FLAGS} -d ATTRIBUTE2=12")   # the extended memory budget, as the game has
vita_create_vpk(frame-view.vpk UCFV00001 eboot.bin VERSION 01.00 NAME "Frame View")

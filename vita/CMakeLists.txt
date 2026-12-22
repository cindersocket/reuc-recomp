# PS Vita and Vita TV: scripts/vita/build.sh -> build-vita/vita/umbrella-speedtest.vpk. No game data goes into the package (README.md in this folder).
include("${VITASDK}/share/vita.cmake" REQUIRED)
set(UC ${CMAKE_SOURCE_DIR})
add_compile_definitions(UC_COMPACT_MEMORY=1 UC_RELAXED_FMA=1 NDEBUG)
add_compile_options(-mthumb -ffp-contract=off -ffunction-sections -fdata-sections)
include(${UC}/cmake/nlohmann_json.cmake)

if(NOT UC_GENERATED_DIR)
  set(UC_GENERATED_DIR "${UC}/generated" CACHE PATH "translated game sources (made by the macOS build: scripts/macos/build.sh)" FORCE)
endif()
if(NOT EXISTS ${UC_GENERATED_DIR}/game_sources.cmake)
  message(FATAL_ERROR "no translated game in ${UC_GENERATED_DIR}: build the macOS version first")
endif()
include(${UC_GENERATED_DIR}/game_sources.cmake)

add_library(uc_vita_common INTERFACE)
foreach(dir runtime runtime/hle common game renderer modding vita)   # by quote only: runtime/sched.h would shadow <sched.h>
  target_compile_options(uc_vita_common INTERFACE "-iquote${UC}/${dir}")
endforeach()
target_link_libraries(uc_vita_common INTERFACE nlohmann_json::nlohmann_json)

file(GLOB uc_runtime_sources CONFIGURE_DEPENDS ${UC}/runtime/*.cpp ${UC}/runtime/hle/*.cpp)
list(FILTER uc_runtime_sources EXCLUDE REGEX "(_win|guest_mem_posix|fatal_posix|crash_report_posix)\\.cpp$")
set(uc_sources main.cpp platform_vita.cpp ${uc_runtime_sources})
foreach(name replay_main cpu_sampler game_pacing game_loop pacing_fixes counter_probe write_trap state_dump intro input_probe entry_probe audio_startup game_input test_state prompt_bridge prompt_hooks)
  list(APPEND uc_sources ${UC}/game/${name}.cpp)
endforeach()
foreach(name gx_vertices gx_packets gx_scene gx_textures texture_replacement gx_transforms gx_materials prompt_draw scene_boundary motion_tracker scene_lights)
  list(APPEND uc_sources ${UC}/renderer/${name}.cpp)
endforeach()
foreach(name dol input_bindings input_prompts input_config gamepad_math gamepad_config wiimote_math wiimote_protocol wiimote_config)
  list(APPEND uc_sources ${UC}/common/${name}.cpp)
endforeach()
foreach(name hook_registry mod_guest_call input_api)
  list(APPEND uc_sources ${UC}/modding/${name}.cpp)
endforeach()

add_library(uc_vita_game STATIC ${UC_GENERATED_SOURCES})
target_include_directories(uc_vita_game PUBLIC ${UC_GENERATED_INCLUDE_DIR})
target_link_libraries(uc_vita_game PUBLIC uc_vita_common)
target_compile_options(uc_vita_game PRIVATE -O2 -w -include ${UC}/game/entry_probe.h)

add_executable(uc_vita ${uc_sources})
target_compile_options(uc_vita PRIVATE -O2 -w)
target_link_libraries(uc_vita PRIVATE uc_vita_game uc_vita_common
  -Wl,--whole-archive pthread -Wl,--no-whole-archive m   # whole: libstdc++ refers to it weakly, and std::thread throws when a piece is missing
  SceDisplay_stub SceCtrl_stub ScePower_stub SceProcessmgr_stub SceIofilemgr_stub SceLibKernel_stub)
target_link_options(uc_vita PRIVATE -Wl,-q -Wl,--gc-sections -Wl,--defsym=__sce_headroom=0x4000 -Wl,--wrap=_write_r -Wl,--wrap=pthread_create)

set(VITA_MKSFOEX_FLAGS "${VITA_MKSFOEX_FLAGS} -d ATTRIBUTE2=12")   # the extended memory budget: about 365 MB for the app
vita_create_self(eboot.bin uc_vita)
vita_create_vpk(umbrella-speedtest.vpk UCVT00001 eboot.bin VERSION 01.00 NAME "Umbrella Speed Test")

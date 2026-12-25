# The tests that build for Linux (cross build, run on the Deck with scripts/linux/deck.py run build-linux/tests/linux/<name>) and for macOS (run them from build-macos/tests/linux).
# Each platform-port task adds its tests here; sources stay in tests/ and are shared with the Windows list in tests/CMakeLists.txt.
function(uc_linux_test name)
  if(TARGET ${name})   # macOS builds tests/CMakeLists.txt too and has it from there
    return()
  endif()
  add_executable(${name} ${CMAKE_CURRENT_SOURCE_DIR}/../${name}.cpp)
  # runtime/ by quote only: runtime/sched.h would otherwise shadow <sched.h>, which glibc's <pthread.h> includes
  target_compile_options(${name} PRIVATE "-iquote${CMAKE_SOURCE_DIR}/runtime")
  target_include_directories(${name} PRIVATE ${CMAKE_SOURCE_DIR}/common)
  if(ARGN)
    target_link_libraries(${name} PRIVATE ${ARGN})
  endif()
  if(APPLE AND NOT name STREQUAL "test_motion_blur_compute")   # that one compares two shader files given by hand
    add_test(NAME ${name} COMMAND ${name})
  endif()
endfunction()

uc_linux_test(test_compat_bswap)
uc_linux_test(test_gx_command uc_gx)
target_include_directories(test_gx_command PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)
uc_linux_test(test_gx_relay uc_gx)
target_include_directories(test_gx_relay PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_compile_options(test_gx_relay PRIVATE "-iquote${CMAKE_SOURCE_DIR}/runtime")   # by quote only: runtime/sched.h would shadow <sched.h>
uc_linux_test(test_front_map uc_gx)
target_include_directories(test_front_map PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)
uc_linux_test(test_gx_vertices uc_gx)
target_include_directories(test_gx_vertices PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)   # check.h
uc_linux_test(test_gx_packets uc_gx)
target_include_directories(test_gx_packets PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)   # check.h
uc_linux_test(test_packet_digest uc_gx)
target_include_directories(test_packet_digest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)   # check.h

add_library(uc_clock_only STATIC ${CMAKE_SOURCE_DIR}/runtime/clock.cpp)   # until the whole runtime links for Linux
target_compile_options(uc_clock_only PUBLIC "-iquote${CMAKE_SOURCE_DIR}/runtime")
set(uc_test_guest_mem $<IF:$<BOOL:${UC_COMPACT_MEMORY}>,guest_mem_compact.cpp,guest_mem_posix.cpp>)
add_library(uc_guest_mem_only STATIC ${CMAKE_SOURCE_DIR}/runtime/${uc_test_guest_mem})   # until the whole runtime links for Linux
uc_linux_test(test_guest_mem_alias uc_guest_mem_only)
target_include_directories(test_guest_mem_alias PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)   # check.h

set(R ${CMAKE_SOURCE_DIR}/runtime)
add_library(uc_crash_only STATIC ${R}/fatal_posix.cpp ${R}/crash_report_posix.cpp ${R}/dispatch.cpp ${R}/trace.cpp ${R}/${uc_test_guest_mem} ${R}/clock.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../mmio_stub.cpp)   # until the whole runtime links for Linux
target_compile_options(uc_crash_only PUBLIC "-iquote${R}")
target_link_libraries(uc_crash_only PUBLIC ${CMAKE_DL_LIBS})   # dladdr, glibc 2.31 keeps it in libdl
uc_linux_test(test_crash_report_posix uc_crash_only)
target_include_directories(test_crash_report_posix PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)   # check.h

add_library(uc_savefs_only STATIC ${R}/savefs_posix.cpp ${R}/save_rollback.cpp)   # until the whole runtime links for Linux
target_compile_options(uc_savefs_only PUBLIC "-iquote${R}")
foreach(t test_savefs test_save_rollback test_savefs_atomic)
  uc_linux_test(${t} uc_savefs_only)
  target_include_directories(${t} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)   # check.h, test_pid.h
endforeach()

add_library(uc_test_pipe_only STATIC ${CMAKE_SOURCE_DIR}/game/test_pipe_posix.cpp)   # the transport alone, without the rest of the test server
target_include_directories(uc_test_pipe_only PUBLIC ${CMAKE_SOURCE_DIR}/game)
uc_linux_test(test_pipe_posix uc_test_pipe_only)
target_include_directories(test_pipe_posix PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)   # check.h, test_pid.h
uc_linux_test(test_path_io uc_path_io)
target_include_directories(test_path_io PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)   # check.h
uc_linux_test(test_config_save_posix uc_input_config)
target_include_directories(test_config_save_posix PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)   # check.h, test_pid.h
uc_linux_test(test_cpu_topology_posix uc_cpu_topology)
target_include_directories(test_cpu_topology_posix PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)   # check.h
uc_linux_test(test_diagnostic_log_posix uc_diagnostics)
target_include_directories(test_diagnostic_log_posix PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)   # check.h, test_pid.h

if(NOT TARGET test_support)
add_library(test_support STATIC ${CMAKE_CURRENT_SOURCE_DIR}/../mmio_stub.cpp)   # the same stubs the Windows tests use
target_link_libraries(test_support PUBLIC uc_runtime)
endif()
foreach(t test_ppc_int test_ppc_mem test_ppc_float test_mmio test_lowmem test_sched test_sched_restore test_os_hle test_dvd test_vi test_exi test_ios test_dsp
          test_gx_audit test_gx_hle test_texture_matrix_hle test_mesh_hle test_sdk_math_hle test_sdk_regs_hle test_leaf_hle test_save_hle test_rollback_memory test_ax_audio_fast)
  if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/../${t}.cpp)
    uc_linux_test(${t} test_support)
    target_include_directories(${t} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)   # check.h
  endif()
endforeach()

target_include_directories(test_gx_hle PRIVATE ${R}/hle)
uc_linux_test(test_matrix_transpose_hle test_support)
if(UC_VITA_CODE)
  uc_linux_test(test_basis_product test_support)
  uc_linux_test(test_tree_batch test_support)
endif()
target_include_directories(test_matrix_transpose_hle PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)
uc_linux_test(test_game_math_hle test_support)
target_include_directories(test_game_math_hle PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)

uc_linux_test(test_skeleton_box test_support)
target_include_directories(test_skeleton_box PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)
uc_linux_test(test_game_kernels test_support)
target_include_directories(test_game_kernels PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)
uc_linux_test(test_device_policy uc_options)
target_include_directories(test_device_policy PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)   # check.h
uc_linux_test(test_frame_limit_cap uc_options uc_game_pacing test_support $<$<NOT:$<OR:$<BOOL:${APPLE}>,$<BOOL:${ANDROID}>>>:rt>)   # macOS and Android have no librt (its calls are in libSystem / Bionic)
target_include_directories(test_frame_limit_cap PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/.. ${CMAKE_SOURCE_DIR}/game)   # check.h, frame_limit_cap.h
find_package(Vulkan REQUIRED)
uc_linux_test(test_pipeline_keys Vulkan::Vulkan)
target_include_directories(test_pipeline_keys PRIVATE ${CMAKE_SOURCE_DIR}/renderer)
uc_linux_test(test_motion_blur_compute Vulkan::Vulkan)   # reference.spv candidate.spv; headless GPU oracle on Deck

foreach(t test_clock test_clock_sleep)
  uc_linux_test(${t} uc_clock_only)
  target_include_directories(${t} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)   # check.h
endforeach()

if(NOT ANDROID)   # no updater on Android (the app is updated by installing it)
# The update stack (updater/posix): tests/test_update_*_posix.cpp
uc_linux_test(test_update_sha256 uc_update_core)
target_include_directories(test_update_sha256 PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)   # check.h
uc_linux_test(test_update_files_posix uc_update_core)
target_include_directories(test_update_files_posix PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)   # check.h
uc_linux_test(test_update_package_posix uc_update_core)
target_include_directories(test_update_package_posix PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/.. ${CMAKE_SOURCE_DIR}/updater)   # check.h
uc_linux_test(test_update_transaction_posix uc_update_core)
target_include_directories(test_update_transaction_posix PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/.. ${CMAKE_SOURCE_DIR}/updater)   # check.h
uc_linux_test(test_update_download uc_update_download)
target_include_directories(test_update_download PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/.. ${CMAKE_SOURCE_DIR}/updater)   # check.h
uc_linux_test(test_update_controller_posix uc_launcher_update)
target_include_directories(test_update_controller_posix PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/.. ${CMAKE_SOURCE_DIR}/updater ${CMAKE_SOURCE_DIR}/launcher)   # check.h
endif()
if(NOT ANDROID)   # the launcher's disc unpacker (Wit): Android has no launcher
add_library(uc_image_unpack_only STATIC ${CMAKE_SOURCE_DIR}/launcher/image_unpack_posix.cpp ${CMAKE_SOURCE_DIR}/launcher/image_unpack_common.cpp)
target_include_directories(uc_image_unpack_only PUBLIC ${CMAKE_SOURCE_DIR}/launcher)
uc_linux_test(test_image_unpack_posix uc_image_unpack_only)
target_include_directories(test_image_unpack_posix PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/.. ${CMAKE_SOURCE_DIR}/launcher)   # check.h
endif()
if(NOT ANDROID)   # the launcher starting the game (launch_game): Android has no launcher
uc_linux_test(test_launch_posix uc_launch_probe uc_netplay)
target_include_directories(test_launch_posix PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/.. ${CMAKE_SOURCE_DIR}/launcher)   # check.h
endif()
uc_linux_test(test_deck_exec_posix uc_deck_game)
target_include_directories(test_deck_exec_posix PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/.. ${CMAKE_SOURCE_DIR}/launcher)   # check.h
add_library(uc_instance_lock_only STATIC ${CMAKE_SOURCE_DIR}/launcher/deck/instance_lock.cpp)
target_include_directories(uc_instance_lock_only PUBLIC ${CMAKE_SOURCE_DIR}/launcher)
uc_linux_test(test_instance_lock_posix uc_instance_lock_only)
target_include_directories(test_instance_lock_posix PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/.. ${CMAKE_SOURCE_DIR}/launcher)   # check.h

uc_linux_test(test_gun_session uc_gun_session test_support)
uc_linux_test(test_tutorial_skip test_support)
uc_linux_test(test_movie_player uc_movie_player)   # its argument: tests/data/counting.ivf
target_include_directories(test_movie_player PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)   # check.h
uc_linux_test(test_art_upscaler uc_art_upscaler)
target_include_directories(test_art_upscaler PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/.. ${CMAKE_SOURCE_DIR}/tools/texture_convert)   # check.h, bc7.h
target_include_directories(test_gun_session PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)   # check.h
uc_linux_test(test_light_gun uc_light_gun_input uc_light_gun_config uc_options test_support)
target_include_directories(test_light_gun PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)   # check.h
if(APPLE AND TARGET translator)   # the platform that has the translator; ctest runs these
  # Random programs translated by the normal emitter and by the Vita one with its options (tools/vitacheck_gen), run on the same registers and memory.
  # Another seed makes other programs: cmake -DUC_VITACHECK_SEED=2.
  set(UC_VITACHECK_SEED 1 CACHE STRING "seed of the random programs of test_ppc_vita")
  add_subdirectory(${CMAKE_SOURCE_DIR}/tools/vitacheck_gen ${CMAKE_BINARY_DIR}/tools/vitacheck_gen)
  set(uc_vitacheck_dir ${CMAKE_CURRENT_BINARY_DIR}/vitacheck)
  file(MAKE_DIRECTORY ${uc_vitacheck_dir})
  set(uc_vitacheck_files ${uc_vitacheck_dir}/programs.cpp)
  foreach(i RANGE 0 39)
    string(LENGTH "${i}" digits)
    if(digits EQUAL 1)
      set(i "0${i}")
    endif()
    list(APPEND uc_vitacheck_files ${uc_vitacheck_dir}/programs.part${i}.cpp)
  endforeach()
  add_custom_command(OUTPUT ${uc_vitacheck_files} COMMAND $<TARGET_FILE:vitacheck_gen> ${uc_vitacheck_dir}/programs.cpp ${UC_VITACHECK_SEED} "none" 40 > ${uc_vitacheck_dir}/shapes.txt DEPENDS vitacheck_gen VERBATIM)
  # its own copy of the runtime files: the whole program must be compiled for translated code of the Vita mode
  add_executable(test_ppc_vita ../test_ppc_vita.cpp ../mmio_stub.cpp ${uc_vitacheck_files} ${R}/dispatch.cpp ${R}/trace.cpp ${R}/clock.cpp ${R}/guest_mem_posix.cpp ${R}/fatal_posix.cpp ${R}/crash_report_posix.cpp)
  target_compile_definitions(test_ppc_vita PRIVATE UC_VITA_CODE=1)
  target_compile_options(test_ppc_vita PRIVATE "-iquote${R}" -O1 -w -UUC_COMPACT_MEMORY -UUC_VITA_MEMORY -UUC_VITA_AUDIT)   # plain guest memory in every configuration
  target_include_directories(test_ppc_vita PRIVATE ${CMAKE_SOURCE_DIR}/common ${CMAKE_CURRENT_SOURCE_DIR}/..)
  add_test(NAME test_ppc_vita COMMAND test_ppc_vita)
endif()

# The Vita's generated fragment programs against GX's rules. The programs are Cg; clang's vector types have the same lanes, so it can run them here.
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    add_executable(tev_cg_programs ${CMAKE_SOURCE_DIR}/tests/tev_cg_programs.cpp ${CMAKE_SOURCE_DIR}/renderer/tev_cg.cpp)
    target_include_directories(tev_cg_programs PRIVATE ${CMAKE_SOURCE_DIR}/renderer)
    add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/tev_cg_programs.inc COMMAND $<TARGET_FILE:tev_cg_programs> ${CMAKE_CURRENT_BINARY_DIR}/tev_cg_programs.inc DEPENDS tev_cg_programs)
    add_executable(test_tev_cg ${CMAKE_SOURCE_DIR}/tests/test_tev_cg.cpp ${CMAKE_SOURCE_DIR}/renderer/tev_cg.cpp ${CMAKE_CURRENT_BINARY_DIR}/tev_cg_programs.inc)
    target_include_directories(test_tev_cg PRIVATE ${CMAKE_SOURCE_DIR}/renderer ${CMAKE_CURRENT_BINARY_DIR})
    add_test(NAME test_tev_cg COMMAND test_tev_cg)
endif()

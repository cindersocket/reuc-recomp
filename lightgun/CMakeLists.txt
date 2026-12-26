# RS3 Reaper light guns for any game: no code of the game around it. See README.md. add_subdirectory() this folder and link `lightgun` (C++20).
cmake_minimum_required(VERSION 3.20)
project(lightgun CXX)
add_library(lightgun_logic STATIC light_gun.cpp light_gun_rack.cpp gun_calibration.cpp)   # reports, players, mode, magazine, calibration: no devices, no system
add_library(lightgun STATIC light_guns.cpp)                                               # and the devices of this system
foreach(name lightgun_logic lightgun)
  target_include_directories(${name} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
  target_compile_features(${name} PUBLIC cxx_std_20)
endforeach()
find_package(Threads REQUIRED)
target_link_libraries(lightgun PUBLIC lightgun_logic Threads::Threads)
if(NOT WIN32)
  add_library(lightgun_sysfs STATIC light_gun_sysfs.cpp)   # where Linux shows the guns; plain files, so every POSIX system can test it
  target_link_libraries(lightgun_sysfs PUBLIC lightgun_logic)
  target_link_libraries(lightgun PUBLIC lightgun_sysfs)
endif()
if(VITA)
  target_sources(lightgun PRIVATE light_gun_vita.cpp)   # the program also links the driver's import library: vita/README.md
elseif(WIN32)
  target_sources(lightgun PRIVATE light_gun_win.cpp)
  target_link_libraries(lightgun PUBLIC setupapi hid cfgmgr32)
elseif(APPLE)
  target_sources(lightgun PRIVATE light_gun_macos.cpp)
  target_link_libraries(lightgun PUBLIC "-framework IOKit" "-framework CoreFoundation")
else()
  target_sources(lightgun PRIVATE light_gun_linux.cpp)
endif()

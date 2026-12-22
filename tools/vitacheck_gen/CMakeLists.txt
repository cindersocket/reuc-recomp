add_executable(vitacheck_gen main.cpp)
target_link_libraries(vitacheck_gen PRIVATE uc_common)
target_include_directories(vitacheck_gen PRIVATE ${CMAKE_SOURCE_DIR}/tests)

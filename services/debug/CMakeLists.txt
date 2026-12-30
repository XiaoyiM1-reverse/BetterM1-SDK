cmake_minimum_required(VERSION 3.21)
if(CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
  project(BetterM1Debug LANGUAGES C)
  include(CTest)
endif()

add_library(betterm1_debug STATIC src/debug.c)
add_library(BetterM1::Debug ALIAS betterm1_debug)
target_compile_features(betterm1_debug PUBLIC c_std_11)
target_include_directories(betterm1_debug PUBLIC include)
target_compile_definitions(betterm1_debug PUBLIC BM_DEBUG_ENABLED=1)
set_target_properties(betterm1_debug PROPERTIES C_EXTENSIONS OFF)
if(CMAKE_SYSTEM_NAME STREQUAL "Generic" AND CMAKE_C_COMPILER MATCHES "arm-none-eabi")
  target_compile_options(betterm1_debug PRIVATE -mcpu=arm926ej-s -marm -mfloat-abi=soft
    -mno-unaligned-access -ffreestanding -fno-builtin -fno-stack-protector
    -fno-pic -fno-pie -fno-common -ffunction-sections -fdata-sections
    $<$<CONFIG:Release>:-Os>)
endif()

if(BUILD_TESTING AND NOT CMAKE_CROSSCOMPILING)
  add_executable(test_debug tests/test_debug.c)
  target_link_libraries(test_debug PRIVATE BetterM1::Debug)
  add_test(NAME debug_state COMMAND test_debug)
  add_executable(test_debug_disabled tests/test_disabled.c)
  target_include_directories(test_debug_disabled PRIVATE include)
  target_compile_features(test_debug_disabled PRIVATE c_std_11)
  add_test(NAME debug_disabled COMMAND test_debug_disabled)
endif()

cmake_minimum_required(VERSION 3.21)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  project(BetterM1Memory LANGUAGES C)
  include(CTest)
endif()

add_library(betterm1_memory STATIC src/m1_memory.c)
add_library(BetterM1::Memory ALIAS betterm1_memory)
target_include_directories(betterm1_memory PUBLIC include)
target_compile_features(betterm1_memory PUBLIC c_std_11)
if(CMAKE_SYSTEM_NAME STREQUAL "Generic" AND CMAKE_C_COMPILER MATCHES "arm-none-eabi")
  target_compile_options(betterm1_memory PRIVATE -mcpu=arm926ej-s -marm -mfloat-abi=soft
    -mno-unaligned-access -ffreestanding -fno-builtin -fno-stack-protector
    -ffunction-sections -fdata-sections $<$<CONFIG:Release>:-Os>)
endif()

if(PROJECT_IS_TOP_LEVEL AND BUILD_TESTING AND NOT CMAKE_CROSSCOMPILING)
  add_executable(test_m1_memory tests/test_memory.c)
  target_link_libraries(test_m1_memory PRIVATE BetterM1::Memory)
  add_test(NAME m1_memory COMMAND test_m1_memory)
endif()

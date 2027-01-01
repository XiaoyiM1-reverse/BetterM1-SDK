cmake_minimum_required(VERSION 3.21)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  project(BetterM1Memory LANGUAGES C)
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

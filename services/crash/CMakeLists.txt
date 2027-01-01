cmake_minimum_required(VERSION 3.21)
if(CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
  project(BetterM1Crash LANGUAGES C)
endif()
add_library(betterm1_crash STATIC src/crash.c)
add_library(BetterM1::Crash ALIAS betterm1_crash)
target_compile_features(betterm1_crash PUBLIC c_std_11)
target_include_directories(betterm1_crash PUBLIC include)
set_target_properties(betterm1_crash PROPERTIES C_EXTENSIONS OFF)
if(CMAKE_SYSTEM_NAME STREQUAL "Generic" AND CMAKE_C_COMPILER MATCHES "arm-none-eabi")
  target_compile_options(betterm1_crash PRIVATE -mcpu=arm926ej-s -marm -mfloat-abi=soft
    -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -fno-pie -fno-common
    $<$<CONFIG:Release>:-Os>)
endif()

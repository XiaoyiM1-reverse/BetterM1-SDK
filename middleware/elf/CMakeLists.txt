cmake_minimum_required(VERSION 3.21)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(BetterM1Elf LANGUAGES C)
endif()

add_library(betterm1_elf STATIC elf_loader.c)
add_library(BetterM1::ELF ALIAS betterm1_elf)
target_compile_features(betterm1_elf PUBLIC c_std_11)
target_include_directories(betterm1_elf PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
if(CMAKE_SYSTEM_NAME STREQUAL "Generic" AND CMAKE_C_COMPILER MATCHES "arm-none-eabi")
    target_compile_options(betterm1_elf PRIVATE $<$<CONFIG:Release>:-Os>
        -mcpu=arm926ej-s -marm -mfloat-abi=soft -mno-unaligned-access
        -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -fno-pie -fno-common)
endif()

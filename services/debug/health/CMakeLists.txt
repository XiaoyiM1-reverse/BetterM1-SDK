cmake_minimum_required(VERSION 3.21)
if(CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
  project(BetterM1Health LANGUAGES C)
  include(CTest)
endif()

add_library(betterm1_health STATIC src/health.c)
add_library(BetterM1::Health ALIAS betterm1_health)
target_compile_features(betterm1_health PUBLIC c_std_11)
target_include_directories(betterm1_health PUBLIC include)
target_compile_definitions(betterm1_health PUBLIC BM_HEALTH_ENABLED=1)
set_target_properties(betterm1_health PROPERTIES C_EXTENSIONS OFF)
if(CMAKE_SYSTEM_NAME STREQUAL "Generic" AND CMAKE_C_COMPILER MATCHES "arm-none-eabi")
  target_compile_options(betterm1_health PRIVATE -mcpu=arm926ej-s -marm -mfloat-abi=soft
    -mno-unaligned-access -ffreestanding -fno-builtin -fno-stack-protector
    -fno-pic -fno-pie -fno-common -ffunction-sections -fdata-sections
    $<$<CONFIG:Release>:-Os>)
endif()

if(BUILD_TESTING AND NOT CMAKE_CROSSCOMPILING)
  add_executable(test_health tests/test_health.c)
  target_link_libraries(test_health PRIVATE BetterM1::Health)
  add_test(NAME health_summary COMMAND test_health)
  add_executable(test_health_disabled tests/test_disabled.c)
  target_include_directories(test_health_disabled PRIVATE include)
  target_compile_features(test_health_disabled PRIVATE c_std_11)
  add_test(NAME health_disabled COMMAND test_health_disabled)
endif()

cmake_minimum_required(VERSION 3.21)
project(BetterM1SDK LANGUAGES C)

add_library(betterm1_bsp STATIC
  bsp/sd/src/m1_sd.c
  bsp/sd/src/sd_poll.c
  bsp/sd/src/sd_probe.c
  bsp/sd/src/m1_sd_probe.c
  bsp/sd/src/m1_sd_owner.c
  bsp/watchdog/m1_watchdog.c
  bsp/timer/m1_timer_channel.c
  bsp/timer/m1_timer_source.c
  bsp/timer/m1_timer.c)
add_library(BetterM1::BSP ALIAS betterm1_bsp)
target_compile_features(betterm1_bsp PUBLIC c_std_11)
target_include_directories(betterm1_bsp PUBLIC
  bsp/include
  bsp/sd/include
  core/include)

if(CMAKE_SYSTEM_NAME STREQUAL "Generic" AND CMAKE_C_COMPILER MATCHES "arm-none-eabi")
  target_compile_options(betterm1_bsp PRIVATE $<$<CONFIG:Release>:-Os>)
  target_compile_options(betterm1_bsp PUBLIC
    -mcpu=arm926ej-s -marm -mfloat-abi=soft -mno-unaligned-access
    -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -fno-pie -fno-common)
  target_link_options(betterm1_bsp INTERFACE -mcpu=arm926ej-s -marm -mfloat-abi=soft)
endif()

add_library(betterm1_storage STATIC bsp/sd/src/blockdev.c)
add_library(BetterM1::Storage ALIAS betterm1_storage)
target_link_libraries(betterm1_storage PUBLIC BetterM1::BSP)
option(BETTERM1_FATFS "Build FatFs adapter" ${PROJECT_IS_TOP_LEVEL})
if(BETTERM1_FATFS)
  add_subdirectory(middleware/fatfs)
endif()

if(PROJECT_IS_TOP_LEVEL)
  include(CTest)
  if(BUILD_TESTING AND NOT CMAKE_CROSSCOMPILING)
    add_subdirectory(bsp/watchdog/model)
    add_executable(test_timer_source bsp/timer/tests/test_m1_timer.c)
    target_link_libraries(test_timer_source PRIVATE BetterM1::BSP)
    add_test(NAME timer_source COMMAND test_timer_source)
    add_executable(test_watchdog_status tests/test_watchdog_status.c)
    target_link_libraries(test_watchdog_status PRIVATE BetterM1::BSP)
    add_test(NAME watchdog_status COMMAND test_watchdog_status)
    add_executable(test_blockdev tests/test_blockdev.c)
    target_link_libraries(test_blockdev PRIVATE BetterM1::Storage)
    add_test(NAME blockdev COMMAND test_blockdev)
    if(BETTERM1_FATFS)
      add_subdirectory(tests/storage)
    endif()
    foreach(test sdhost_model sd_poll sd_write sd_window dma_model mmio cpu timer m1_sd_probe m1_sd_owner)
      add_executable(test_${test} tests/test_${test}.c)
      target_include_directories(test_${test} PRIVATE bsp/sd/model)
      target_link_libraries(test_${test} PRIVATE BetterM1::BSP)
      add_test(NAME ${test} COMMAND test_${test})
    endforeach()
    target_sources(test_sdhost_model PRIVATE bsp/sd/model/sdhost_model.c)
    target_sources(test_sd_poll PRIVATE bsp/sd/model/sdhost_model.c)
    target_sources(test_sd_window PRIVATE bsp/sd/model/sd_window.c)
    target_sources(test_dma_model PRIVATE bsp/sd/model/dma_model.c)
    add_executable(test_m1_sd_gate tests/m1_sd_register_model.c)
    target_include_directories(test_m1_sd_gate PRIVATE bsp/sd/model)
    target_link_libraries(test_m1_sd_gate PRIVATE BetterM1::BSP)
    add_test(NAME m1_sd_gate COMMAND test_m1_sd_gate)

    add_executable(test_m1_sd_probe_success tests/test_m1_sd_probe_success.c)
    target_link_libraries(test_m1_sd_probe_success PRIVATE BetterM1::BSP)
    add_test(NAME m1_sd_probe_success COMMAND test_m1_sd_probe_success)
  endif()
endif()

option(BETTERM1_ELF "Build bounded ELF32 loader" ${PROJECT_IS_TOP_LEVEL})
option(BETTERM1_LOG "Build RAM logging service" ${PROJECT_IS_TOP_LEVEL})
if(BETTERM1_ELF)
  add_subdirectory(middleware/elf)
endif()
if(BETTERM1_LOG)
  add_subdirectory(services/log)
endif()

option(BETTERM1_TRACE "Build bounded event recorder" ${PROJECT_IS_TOP_LEVEL})
if(BETTERM1_TRACE)
  add_subdirectory(services/trace)
endif()
set(BETTERM1_USB_BACKEND LEGACY_MODEL CACHE STRING "LEGACY_MODEL or FOTG210")
if(NOT BETTERM1_USB_BACKEND MATCHES "^(LEGACY_MODEL|FOTG210)$")
  message(FATAL_ERROR "Unknown USB backend")
endif()
option(BETTERM1_MEMORY "Build address and ownership checks" ${PROJECT_IS_TOP_LEVEL})
option(BETTERM1_USB "Build injected USB controller backend" OFF)
option(BETTERM1_TINYUSB "Build the CDC device stack with injected USB backend" OFF)
if(BETTERM1_MEMORY)
  add_subdirectory(bsp/memory)
endif()
if(BETTERM1_USB OR BETTERM1_TINYUSB)
  add_subdirectory(bsp/usb)
  if(NOT CMAKE_CROSSCOMPILING)
    add_subdirectory(bsp/usb/model)
    add_subdirectory(bsp/usb/model_fotg210)
  endif()
  add_subdirectory(bsp/usb/board)
  if(BETTERM1_TINYUSB)
    add_subdirectory(middleware/tinyusb)
    if(BETTERM1_LOG AND BETTERM1_USB_BACKEND STREQUAL "LEGACY_MODEL")
      add_subdirectory(services/usb_log)
    endif()
  endif()
endif()

if(BUILD_TESTING AND NOT CMAKE_CROSSCOMPILING AND PROJECT_IS_TOP_LEVEL)
  add_subdirectory(bsp/cache)
endif()

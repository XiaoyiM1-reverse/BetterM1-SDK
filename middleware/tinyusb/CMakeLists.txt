set(tusb_src "${CMAKE_CURRENT_SOURCE_DIR}/../../third_party/tinyusb/src")
if(CMAKE_C_COMPILER_ID STREQUAL "MSVC")
  include(msvc.cmake)
endif()

add_library(betterm1_tinyusb STATIC
  ${tusb_src}/tusb.c
  ${tusb_src}/common/tusb_fifo.c
  ${tusb_src}/device/usbd.c
  ${tusb_src}/class/cdc/cdc_device.c)
add_library(BetterM1::TinyUSB ALIAS betterm1_tinyusb)
target_compile_features(betterm1_tinyusb PUBLIC c_std_11)
target_include_directories(betterm1_tinyusb PUBLIC include)
target_include_directories(betterm1_tinyusb SYSTEM PUBLIC ${tusb_src})
target_link_libraries(betterm1_tinyusb PUBLIC BetterM1::USB)
if(CMAKE_C_COMPILER_ID STREQUAL "MSVC")
  target_compile_options(betterm1_tinyusb PUBLIC /Zc:preprocessor /utf-8)
endif()

add_library(betterm1_cdc STATIC m1_cdc.c)
add_library(BetterM1::CDC ALIAS betterm1_cdc)
target_link_libraries(betterm1_cdc PUBLIC BetterM1::TinyUSB)
if(CMAKE_SYSTEM_NAME STREQUAL "Generic" AND CMAKE_C_COMPILER MATCHES "arm-none-eabi")
  target_compile_options(betterm1_tinyusb PRIVATE $<$<CONFIG:Release>:-Os>)
  target_compile_options(betterm1_cdc PRIVATE $<$<CONFIG:Release>:-Os>)
endif()

if(BUILD_TESTING AND NOT CMAKE_CROSSCOMPILING AND TARGET BetterM1::USBModel)
  add_executable(test_tinyusb_cdc test_tinyusb_cdc.c)
  target_link_libraries(test_tinyusb_cdc PRIVATE BetterM1::CDC BetterM1::USBModel)
  add_test(NAME tinyusb_cdc COMMAND test_tinyusb_cdc)
  set_tests_properties(tinyusb_cdc PROPERTIES TIMEOUT 10)
endif()

cmake_minimum_required(VERSION 3.21)
project(UsbReadonlySnapshot LANGUAGES C)
include(CTest)

set(BETTERM1_SDK_SOURCE "${CMAKE_CURRENT_LIST_DIR}/../../../BetterM1-SDK" CACHE PATH "Local SDK source")
add_executable(test_usb_readonly test_sample.c)
target_compile_features(test_usb_readonly PRIVATE c_std_11)
target_include_directories(test_usb_readonly PRIVATE
  "${BETTERM1_SDK_SOURCE}/bsp/usb/include" "${BETTERM1_SDK_SOURCE}/bsp/usb/model")
target_compile_options(test_usb_readonly PRIVATE
  $<$<C_COMPILER_ID:MSVC>:/W4;/WX>
  $<$<C_COMPILER_ID:GNU,Clang>:-Wall;-Wextra;-Werror>)
add_test(NAME usb_readonly_snapshot COMMAND test_usb_readonly)

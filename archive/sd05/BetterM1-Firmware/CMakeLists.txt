cmake_minimum_required(VERSION 3.21)
project(BetterM1Firmware LANGUAGES C ASM)

if(NOT CMAKE_C_COMPILER MATCHES "arm-none-eabi")
  message(FATAL_ERROR "Use cmake --preset arm-release or arm-local")
endif()

include(FetchContent)
FetchContent_Declare(betterm1_sdk
  GIT_REPOSITORY https://github.com/XiaoyiM1-reverse/BetterM1-SDK.git
  GIT_TAG 5a34f5dddcf6dd92bf208eed493ea90259cbea55)
FetchContent_MakeAvailable(betterm1_sdk)
message(STATUS "BetterM1-SDK source: ${betterm1_sdk_SOURCE_DIR}")

add_executable(firmware startup/reset.S app/main.c)
target_link_libraries(firmware PRIVATE BetterM1::BSP)
target_compile_options(firmware PRIVATE -Wall -Wextra -Werror)
set(layout "${CMAKE_CURRENT_SOURCE_DIR}/linker/model.ld")
set_target_properties(firmware PROPERTIES OUTPUT_NAME MAIN SUFFIX .ELF LINK_DEPENDS "${layout}")
target_link_options(firmware PRIVATE -nostdlib -Wl,--gc-sections,--build-id=none
  "-Wl,-Map,${CMAKE_CURRENT_BINARY_DIR}/MAIN.map" "-T${layout}")

# Capture binutils output without relying on shell redirection or host locale.
set(reports "${CMAKE_CURRENT_SOURCE_DIR}/cmake/reports.cmake")
set_property(TARGET firmware APPEND PROPERTY LINK_DEPENDS "${reports}")
add_custom_command(TARGET firmware POST_BUILD
  BYPRODUCTS MAIN.map MAIN.lst MAIN.sym MAIN.readelf.txt
  COMMAND "${CMAKE_COMMAND}" "-DOBJDUMP=${CMAKE_OBJDUMP}" "-DNM=${CMAKE_NM}"
          "-DREADELF=${CMAKE_READELF}" "-DELF=$<TARGET_FILE:firmware>" -P "${reports}"
  VERBATIM)

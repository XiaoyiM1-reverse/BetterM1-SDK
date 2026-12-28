add_library(betterm1_log STATIC src/log.c)
add_library(BetterM1::Log ALIAS betterm1_log)
target_compile_features(betterm1_log PUBLIC c_std_11)
target_include_directories(betterm1_log PUBLIC include)
set(BETTERM1_LOG_CAPACITY "" CACHE STRING "Ring bytes (empty: header default 256; use 2048 for 2 KiB)")
if(NOT "${BETTERM1_LOG_CAPACITY}" STREQUAL "")
  if(NOT BETTERM1_LOG_CAPACITY MATCHES "^[1-9][0-9]*$" OR BETTERM1_LOG_CAPACITY LESS 2)
    message(FATAL_ERROR "BETTERM1_LOG_CAPACITY must be a decimal integer >= 2")
  endif()
  target_compile_definitions(betterm1_log PUBLIC BETTERM1_LOG_CAPACITY=${BETTERM1_LOG_CAPACITY}u)
endif()
set_target_properties(betterm1_log PROPERTIES C_EXTENSIONS OFF)
if(BUILD_TESTING AND NOT CMAKE_CROSSCOMPILING)
  add_executable(test_log tests/test_log.c)
  target_link_libraries(test_log PRIVATE BetterM1::Log)
  add_test(NAME log COMMAND test_log)
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "Generic" AND CMAKE_C_COMPILER MATCHES "arm-none-eabi")
  target_compile_options(betterm1_log PRIVATE -mcpu=arm926ej-s -marm -mfloat-abi=soft
    -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -fno-pie -fno-common
    $<$<CONFIG:Release>:-Os>)
endif()

option(BETTERM1_LOG_HOST_EASYLOGGER "Build the hosted EasyLogger adapter" OFF)
option(BETTERM1_LOG_ARM_EASYLOGGER "Build optional ARM formatter (needs libc)" OFF)
if((BETTERM1_LOG_HOST_EASYLOGGER AND NOT CMAKE_CROSSCOMPILING) OR
   (BETTERM1_LOG_ARM_EASYLOGGER AND CMAKE_CROSSCOMPILING))
  set(easylogger_root "${CMAKE_CURRENT_SOURCE_DIR}/../../third_party/easylogger")
  add_library(betterm1_log_easylogger STATIC
    "${easylogger_root}/src/elog.c" "${easylogger_root}/src/elog_utils.c"
    src/elog_port.c)
  add_library(BetterM1::EasyLogger ALIAS betterm1_log_easylogger)
  target_link_libraries(betterm1_log_easylogger PUBLIC BetterM1::Log)
  target_include_directories(betterm1_log_easylogger PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/config" "${easylogger_root}/include")
  if(CMAKE_CROSSCOMPILING)
    target_compile_options(betterm1_log_easylogger PRIVATE -mcpu=arm926ej-s -marm
      -mfloat-abi=soft -mno-unaligned-access -ffreestanding $<$<CONFIG:Release>:-Os>)
  elseif(BUILD_TESTING)
    add_executable(test_easylogger tests/test_easylogger.c)
    target_link_libraries(test_easylogger PRIVATE BetterM1::EasyLogger)
    add_test(NAME easylogger_ring COMMAND test_easylogger)
  endif()
endif()

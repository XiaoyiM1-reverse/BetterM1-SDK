option(BETTERM1_FATFS_READONLY "Build FatFs without write support" OFF)

set(_fatfs_upstream "${CMAKE_CURRENT_LIST_DIR}/../../third_party/fatfs/source")
add_library(betterm1_fatfs STATIC "${_fatfs_upstream}/ff.c" diskio.c)
add_library(BetterM1::FatFs ALIAS betterm1_fatfs)
target_compile_features(betterm1_fatfs PUBLIC c_std_11)
target_include_directories(betterm1_fatfs PUBLIC
  "${CMAKE_CURRENT_LIST_DIR}/include"
  "${_fatfs_upstream}")
target_link_libraries(betterm1_fatfs PUBLIC BetterM1::Storage)
target_compile_definitions(betterm1_fatfs PUBLIC
  BETTERM1_FATFS_READONLY=$<BOOL:${BETTERM1_FATFS_READONLY}>)
if(CMAKE_SYSTEM_NAME STREQUAL "Generic" AND CMAKE_C_COMPILER MATCHES "arm-none-eabi")
  target_compile_options(betterm1_fatfs PRIVATE $<$<CONFIG:Release>:-Os>)
endif()
unset(_fatfs_upstream)

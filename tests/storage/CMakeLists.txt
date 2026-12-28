find_package(Python3 REQUIRED COMPONENTS Interpreter)
add_executable(test_fat32 test_fat32.c)
target_link_libraries(test_fat32 PRIVATE BetterM1::FatFs)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang" AND NOT MSVC)
  target_compile_options(test_fat32 PRIVATE -Wall -Wextra -Werror)
endif()
add_test(NAME storage_fat32 COMMAND "${Python3_EXECUTABLE}" -B
  "${CMAKE_CURRENT_SOURCE_DIR}/run_fat32.py" "$<TARGET_FILE:test_fat32>"
  $<$<BOOL:${BETTERM1_FATFS_READONLY}>:--readonly>)

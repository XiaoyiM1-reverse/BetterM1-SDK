add_library(betterm1_usb STATIC src/m1_usb.c)
add_library(BetterM1::USB ALIAS betterm1_usb)
target_compile_features(betterm1_usb PUBLIC c_std_11)
target_include_directories(betterm1_usb PUBLIC include)
if(CMAKE_SYSTEM_NAME STREQUAL "Generic" AND CMAKE_C_COMPILER MATCHES "arm-none-eabi")
  target_compile_options(betterm1_usb PRIVATE $<$<CONFIG:Release>:-Os>)
  target_compile_options(betterm1_usb PUBLIC
    -mcpu=arm926ej-s -marm -mfloat-abi=soft -mno-unaligned-access
    -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -fno-pie -fno-common)
  target_link_options(betterm1_usb INTERFACE -mcpu=arm926ej-s -marm -mfloat-abi=soft)
endif()

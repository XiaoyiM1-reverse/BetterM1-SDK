# TinyUSB has no cl.exe compiler branch. Adapt the pinned sources in the
# binary tree only; leave the upstream source and all GCC builds untouched.
set(msvc_src "${CMAKE_CURRENT_BINARY_DIR}/tinyusb-msvc")
file(GLOB_RECURSE tusb_files RELATIVE "${tusb_src}" "${tusb_src}/*.c" "${tusb_src}/*.h")
foreach(rel IN LISTS tusb_files)
  if(rel STREQUAL "common/tusb_compiler.h" OR rel STREQUAL "device/usbd.c")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${tusb_src}/${rel}")
    file(READ "${tusb_src}/${rel}" text)
    if(rel STREQUAL "common/tusb_compiler.h")
      string(REPLACE "#error \"Compiler attribute porting is required\""
        "#include \"tusb_msvc.h\"" text "${text}")
    else()
      # MSVC lacks weak functions. Omit only the three defaults implemented
      # by the SDK DCD. Other callbacks retain TinyUSB's default behavior.
      string(REGEX REPLACE "TU_ATTR_WEAK (bool|void) dcd_(deinit|connect|disconnect)\\(uint8_t rhport\\) [{][^}]*[}]" "" text "${text}")
    endif()
    file(CONFIGURE OUTPUT "${msvc_src}/${rel}" CONTENT "${text}" @ONLY)
  else()
    configure_file("${tusb_src}/${rel}" "${msvc_src}/${rel}" COPYONLY)
  endif()
endforeach()
set(tusb_src "${msvc_src}")

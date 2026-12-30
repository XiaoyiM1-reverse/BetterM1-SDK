ENTRY(_start)
SECTIONS {
  . = 0x015da020;
  .text : { KEEP(*(.yiloader_boot02_entry)) *(.text .text.*) *(.rodata .rodata.*) }
  __code_end = .;
  .state 0x015dc000 : {
    __state_start = .; LONG(0); . += 1020; __state_end = .;
    __stack_low = .; . += 32;
    __stack_start = .; . += 8192; __stack_end = .;
    . += 32; __stack_high_end = .;
  }
  .left 0x015e3fe0 : { __guard_before = .; LONG(0); . += 28; }
  .isolated : { __isolated_start = .; LONG(0); . += 65532; __isolated_end = .; }
  .right : { __guard_after = .; LONG(0); . += 28; __image_end = .; }
  .unexpected : { *(.data .data.* .bss .bss.* COMMON) }
  /DISCARD/ : { *(.ARM.exidx* .ARM.extab* .comment .note*) }
}
ASSERT(__code_end - _start <= 4096, "code budget")
ASSERT(__stack_high_end <= __guard_before && SIZEOF(.unexpected) == 0, "state layout")
ASSERT(__isolated_start == 0x015e4000 && SIZEOF(.isolated) == 65536, "Alpha2 slot")
ASSERT(__image_end == 0x015f4020, "image layout")

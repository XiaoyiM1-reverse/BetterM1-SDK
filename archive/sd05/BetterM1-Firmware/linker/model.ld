/* Offline ELF fixture, not a verified camera memory map. */
ENTRY(_start)
PHDRS {
  code PT_LOAD FLAGS(5);
  data PT_LOAD FLAGS(6);
}
SECTIONS {
  .vectors 0 : { KEEP(*(.vectors)) } :code
  .text 0x2000 : { KEEP(*(.text.reset)) *(.text .text.*) } :code
  .rodata : { *(.rodata .rodata.*) } :code
  . = ALIGN(0x1000);
  .data : { *(.data .data.*) } :data
  .bss (NOLOAD) : {
    . = ALIGN(4);
    __bss_start = .;
    *(.bss .bss.* COMMON)
    . = ALIGN(8);
    __bss_end = .;
  } :data
  .stack (NOLOAD) : {
    __stack_bottom = .;
    . += 4096;
    __stack_top = .;
  } :data
  ASSERT(_start == 0 && SIZEOF(.vectors) == 32, "invalid ARM vectors")
  ASSERT(reset == 0x2000 && SIZEOF(.rodata) > 0, "missing reset or rodata")
  ASSERT(SIZEOF(.data) > 0 && LOADADDR(.data) == ADDR(.data), "loader must initialize data in place")
  ASSERT(SIZEOF(.bss) > 0 && (__stack_top & 7) == 0, "invalid BSS or stack")
  ASSERT(__stack_top <= 0x100000, "offline memory budget exceeded")
}

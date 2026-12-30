/* f2 fetches code at low addresses. All writable state uses uncached RAM.
   Keep FatFs static variables inside the file-backed module, even BSS. */
ENTRY(_start)
SECTIONS {
  . = 0x015da020;
  .text : { KEEP(*(.yiloader_boot02_entry)) *(.text .text.*) *(.rodata .rodata.*) . = ALIGN(32); }
  .yldata : { KEEP(*(.yldata .yldata.*)) . = ALIGN(32); }
  . = . + 0x40000000;
  .rw : AT(ADDR(.rw)-0x40000000) {
    LONG(0) . = ALIGN(32);
    *(.data .data.*) *(.bss .bss.* COMMON)
    . = ALIGN(4);
  }
  __image_end = . - 0x40000000;
  ASSERT(__image_end <= 0x015da000 + 77488, "module too large")
  /DISCARD/ : { *(.ARM.exidx* .ARM.extab* .comment .note* .ARM.attributes) }
}

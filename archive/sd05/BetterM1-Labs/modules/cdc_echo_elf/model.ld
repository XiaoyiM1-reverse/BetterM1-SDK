ENTRY(echo_model_entry)
PHDRS { code PT_LOAD FLAGS(5); ram PT_LOAD FLAGS(6); }
SECTIONS {
  . = 0x01000000; /* Emulator address only. */
  .text : { *(.text*) *(.rodata*) } :code
  .ARM.exidx : { *(.ARM.exidx*) } :code
  . = ALIGN(4096);
  .data : { *(.data*) } :ram
  .bss (NOLOAD) : { *(.bss*) *(COMMON) } :ram
}

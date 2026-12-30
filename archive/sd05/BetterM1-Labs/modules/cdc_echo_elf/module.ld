ENTRY(module_main)
SECTIONS
{
  . = 0x00100000;
  .text : { *(.text.module_main) *(.text*) *(.rodata*) }
  .data : { *(.data*) }
  .bss (NOLOAD) : { *(.bss*) *(COMMON) }
  /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}

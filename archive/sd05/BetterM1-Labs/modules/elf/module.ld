ENTRY(module_main)
PHDRS { code PT_LOAD FLAGS(5); rw PT_LOAD FLAGS(6); }
SECTIONS {
 . = 0x015e2000;
 .text : { *(.text*) *(.rodata*) } :code
 . = ALIGN(4096);
 .data : { *(.data*) } :rw
 .bss : { *(.bss*) *(COMMON) } :rw
 ASSERT(. <= 0x015e6000, "module reaches stack")
}

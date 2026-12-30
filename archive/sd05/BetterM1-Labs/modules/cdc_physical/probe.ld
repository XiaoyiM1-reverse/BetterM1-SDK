ENTRY(probe)
PHDRS { code PT_LOAD FLAGS(5); rw PT_LOAD FLAGS(6); }
SECTIONS {
 . = 0x015e4000;
 .text : { *(.text*) *(.rodata*) } :code
 . = 0x415e5000;
 .data : { *(.data*) } :rw
 .bss : { *(.bss*) *(COMMON) } :rw
 /DISCARD/ : { *(.ARM.exidx* .ARM.extab*) }
}

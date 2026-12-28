/* Synthetic address space for link verification only. */
ENTRY(_start)
MEMORY { RAM (rwx) : ORIGIN = 0x10000000, LENGTH = 16K }
PHDRS { code PT_LOAD FLAGS(5); data PT_LOAD FLAGS(6); }
SECTIONS {
    .text : { KEEP(*(.text.entry)) *(.text*) *(.rodata*) } > RAM :code
    .data : { *(.data*) } > RAM :data
    .bss (NOLOAD) : {
        . = ALIGN(4);
        __bss_start = .;
        *(.bss*) *(COMMON)
        . = ALIGN(4);
        __bss_end = .;
    } > RAM :data
    __stack_top = ORIGIN(RAM) + LENGTH(RAM);
    ASSERT(__bss_end <= __stack_top - 1024, "RAM example: stack overlaps image")
}

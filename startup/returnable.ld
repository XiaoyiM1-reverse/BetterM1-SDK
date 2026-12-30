OUTPUT_ARCH(arm)
ENTRY(_start)

/* The RW alias addresses the same physical RAM at a +0x40000000 offset. */
__stack_top = 0x415f4000;
__stack_guard = __stack_top - 0x2000 - 32;
MEMORY {
    RX (rx) : ORIGIN = 0x015e4000, LENGTH = 0xa000
    RW (rw) : ORIGIN = 0x415ee000, LENGTH = __stack_guard - 0x415ee000
}
PHDRS {
    code PT_LOAD FLAGS(5);
    data PT_LOAD FLAGS(6);
}
SECTIONS {
    .text : {
        KEEP(*(.text.entry))
        *(.text .text.* .rodata .rodata.*)
        . = ALIGN(4);
    } > RX :code
    .ARM.extab : { *(.ARM.extab*) } > RX :code
    .ARM.exidx : { *(.ARM.exidx*) } > RX :code
    .data : {
        *(.data .data.*)
        . = ALIGN(4);
    } > RW :data
    .bss (NOLOAD) : {
        __bss_start__ = .;
        *(.bss .bss.* COMMON)
        . = ALIGN(4);
        __bss_end__ = .;
    } > RW :data
    ASSERT(_start == ORIGIN(RX), "wrong ARM entry")
    ASSERT(__bss_end__ <= __stack_guard, "RW overlaps stack guard")
    ASSERT(SIZEOF(.data) + SIZEOF(.bss) > 0, "module requires an RW segment")
}

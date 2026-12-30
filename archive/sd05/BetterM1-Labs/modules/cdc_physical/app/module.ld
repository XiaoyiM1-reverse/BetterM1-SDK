OUTPUT_FORMAT(elf32-littlearm)
OUTPUT_ARCH(arm)
ENTRY(module_entry)

PHDRS {
    rx PT_LOAD FLAGS(5);
    rw PT_LOAD FLAGS(6);
}

__slot_base = 0x015e4000;
__ram_alias = 0x40000000;
__slot_end = __slot_base + 0x10000;
__guard_start = __slot_end + __ram_alias - 0x2000 - 0x20;

SECTIONS {
    .text __slot_base : {
        KEEP(*(.text.module_entry))
        *(.text .text.*)
        *(.rodata .rodata.*)
        . = ALIGN(4);
    } :rx
    __rx_end = .;

    /* Explicit AT ensures VMA == LMA even though the virtual addresses are
     * separated by the cached/uncached alias displacement. */
    __rw_start = DEFINED(HOSTED_ACTIVE) ? 0x415ee000 : ALIGN(__rx_end, 0x1000) + __ram_alias;
    .data __rw_start : AT(__rw_start) {
        KEEP(*(.gate_report))
        __report_end = .;
        *(.data .data.*)
    } :rw
    .bss (NOLOAD) : AT(ADDR(.bss)) {
        *(.bss .bss.*)
        *(COMMON)
    } :rw
    __rw_end = .;

    /DISCARD/ : {
        *(.ARM.exidx* .ARM.extab* .eh_frame* .note* .comment*)
    }
}

ASSERT(module_entry == __slot_base, "module_entry moved from the slot base")
ASSERT(DEFINED(HOSTED_ACTIVE) ? (gate_report == __rw_start && __report_end == __rw_start + 424) : 1,
       "Hosted configuration trace requires 106 words at RW base")
ASSERT(__rw_start - __ram_alias >= __rx_end, "RX and RW overlap via alias")
ASSERT(__rw_end <= __guard_start, "image reaches the protected guard/stack")

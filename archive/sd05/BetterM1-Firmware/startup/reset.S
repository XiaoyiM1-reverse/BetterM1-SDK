.syntax unified
.arm
.section .vectors, "ax", %progbits
.global _start
.type _start, %function
_start:
    b reset
    .rept 7
    b halt
    .endr
.size _start, . - _start

.section .text.reset, "ax", %progbits
.global reset
.type reset, %function
reset:
    @ Privileged ARM model: SVC, IRQ and FIQ masked. PT_LOAD supplied .data.
    msr cpsr_c, #0xd3
    ldr sp, =__stack_top
    ldr r0, =__bss_start
    ldr r1, =__bss_end
    mov r2, #0
1:  cmp r0, r1
    strlo r2, [r0], #4
    blo 1b
    bl main
.size reset, . - reset
.global halt
.type halt, %function
halt:
    b halt
.size halt, . - halt
.ltorg

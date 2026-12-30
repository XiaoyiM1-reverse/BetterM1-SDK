/* Returnable ARM entry. The loader has loaded data, zeroed BSS and
 * supplied an eight-byte aligned stack and a valid return address. */
.syntax unified
.cpu arm926ej-s
.arm
.section .text.entry,"ax",%progbits
.global _start
.type _start, %function
_start:
    push {r4, lr}      /* keep SP aligned across the AAPCS call */
    bl main            /* int main(void); no service table */
    pop {r4, lr}
    bx lr              /* preserve the result in r0 */
.size _start, . - _start
.section .note.GNU-stack,"",%progbits

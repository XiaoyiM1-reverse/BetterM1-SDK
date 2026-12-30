.syntax unified
.arch armv5te
.arm
.text
.global mem_l1r_yield
.type mem_l1r_yield,%function
/* Emulator replaces this function. No polling, no real Worker sleep. */
mem_l1r_yield:
    mvn r0, #0
    bx lr
.size mem_l1r_yield,.-mem_l1r_yield

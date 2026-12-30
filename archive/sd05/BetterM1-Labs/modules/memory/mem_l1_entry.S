.syntax unified
.arch armv5te
.arm
.text
.global mem_l1_enter
.type mem_l1_enter,%function
/* r0: report, r1: private stack top. Keep host SP in a callee-saved register. */
mem_l1_enter:
    push {r4-r6,lr}
    mov r4, sp
    mov r5, r0
    str r4, [r5,#32]
    mov sp, r1
    str sp, [r5,#36]
    bl mem_l1_run
    mov sp, r4
    str sp, [r5,#40]
    pop {r4-r6,pc}
.size mem_l1_enter,.-mem_l1_enter

.syntax unified
.arm
.section .host_call,"ax",%progbits
.global run_fixed
.type run_fixed,%function
run_fixed:
    push {r4-r11, ip, lr}
    mov r4, sp
    ldr sp, =__stack_top
    bl main
    mov sp, r4
    pop {r4-r11, ip, pc}
.size run_fixed, .-run_fixed
.ltorg

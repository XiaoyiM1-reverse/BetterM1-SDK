.arm
.global invoke
.type invoke,%function
invoke:
    push {r4-r11,ip,lr}
    mov r4,sp
    mov ip,r0
    mov r0,r1
    mov sp,r2
    blx ip
    mov sp,r4
    pop {r4-r11,ip,pc}

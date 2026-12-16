    .syntax unified
    .thumb
    .section .xb_entry, "ax"
    .globl _start
    .thumb_func
_start:
    ldr r0, =__stack_top
    mov sp, r0
    /* Enable CP10/CP11 (FPU) */
    ldr r0, =0xE000ED88
    ldr r1, [r0]
    orr r1, r1, #(0xF << 20)
    str r1, [r0]
    dsb
    isb
    ldr r1, =__bss_start
    ldr r2, =__bss_end
    movs r3, #0
1:  cmp r1, r2
    bhs 2f
    str r3, [r1], #4
    b 1b
2:  movs r0, #0
    movs r1, #0
    bl main
    bl xb_finish
3:  b 3b

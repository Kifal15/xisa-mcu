    .syntax unified
    .thumb
    .section .start, "ax"
    .globl _start
    .thumb_func
_start: ldr r0, =__stack_top
    mov sp, r0
#ifdef XC_DMR
    bl early                     /* write protection first: from here on this core can only damage itself */
#endif
    ldr r0, =0xE000ED88          /* enable the FPU */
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
2:  bl main
3:  b 3b

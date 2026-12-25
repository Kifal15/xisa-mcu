/* Entry of an Arm payload. Core 0: called by the host like a function, returns
 * through xh_exit. Core 1: entered from the bootrom, never returns. */
#include "xh.h"
    .syntax unified
    .thumb
    .section .start, "ax"
    .globl _start
    .thumb_func
_start:
    cpsid i
    ldr r0, =0xE000ED88          /* CPACR: enable the FPU */
    ldr r1, [r0]
    orr r1, r1, #(0xF << 20)
    str r1, [r0]
    dsb
    isb
    ldr r3, =0xE000ED08          /* VTOR */
    ldr r0, =0xD0000000
    ldr r2, [r0]                 /* SIO CPUID: 0 or 1 */
    cbnz r2, 1f
    push {r4-r11, lr}            /* core 0: keep the host's state */
    vpush {s16-s31}
    mrs r4, msplim
    ldr r5, [r3]
    ldr r1, =0xE000E100          /* NVIC ISER0, ISER1 */
    ldrd r6, r7, [r1]
    push {r4-r7}
    ldr r4, =XH_BASE + XH_HOST_SP
    str sp, [r4]
1:  movs r1, #0
    msr msplim, r1
    ldr r1, =__stack_top
    mov sp, r1
    ldr r1, =vectors
    str r1, [r3]
    mvn r1, #0
    str r1, [r0, #0x1BC]         /* MTIMECMPH = ~0: alarm off */
    ldr r1, =0xE000E100          /* NVIC: only the alarm, IRQ 29 */
    mvn r2, #0
    str r2, [r1, #0x80]          /* ICER0, ICER1 */
    str r2, [r1, #0x84]
    mov r2, #(1 << 29)
    str r2, [r1, #0x180]         /* ICPR0 */
    str r2, [r1]                 /* ISER0 */
    ldr r1, =__bss_start
    ldr r2, =__bss_end
    movs r3, #0
2:  cmp r1, r2
    bhs 3f
    str r3, [r1], #4
    b 2b
3:  dsb
    isb
    cpsie i
    bl main
4:  b 4b
    .pool

    .text
    .globl xh_exit
    .thumb_func
xh_exit:
    cpsid i
    ldr r0, =0xE000E180
    mvn r1, #0
    str r1, [r0]                 /* ICER0 */
    ldr r0, =XH_BASE + XH_HOST_SP
    ldr r0, [r0]
    mov sp, r0
    pop {r4-r7}
    ldr r3, =0xE000E100
    strd r6, r7, [r3]            /* the host's interrupts, still masked by PRIMASK */
    ldr r3, =0xE000ED08
    str r5, [r3]
    msr msplim, r4
    dsb
    isb
    vpop {s16-s31}
    pop {r4-r11, pc}

    .thumb_func
alarm:                           /* r0-r3, r12 are stacked by hardware */
    ldr r3, =0xD0000000
    mvn r1, #0
    str r1, [r3, #0x1BC]
    ldr r2, [r3]
    ldr r1, =XH_BASE + XH_FLAG
    ldr r0, [r1, r2, lsl #2]
    cbz r0, 1f
    movs r3, #0
    str r3, [r1, r2, lsl #2]
    movs r3, #1
    str r3, [r0]
1:  dsb                          /* the interrupt line must be low before the return */
    bx lr

    .thumb_func
fault:                           /* record it and stop; the watchdog resets the chip and the host reports it */
    ldr r3, =0xD0000000
    ldr r3, [r3]
    ldr r0, =XH_BASE + XH_FAULT
    add r0, r0, r3, lsl #4
    mrs r1, ipsr
    ldr r2, =0xE000ED28          /* CFSR */
    ldr r3, [r2]
    orr r1, r1, r3, lsl #8       /* exception number, CFSR << 8 */
    str r1, [r0]
    ldr r1, [sp, #24]            /* pc */
    str r1, [r0, #4]
    ldr r1, [r2, #16]            /* BFAR */
    str r1, [r0, #8]
    movs r1, #1
    str r1, [r0, #12]
2:  b 2b
    .pool

    .section .vectors, "a"
    .balign 512
vectors:
    .word __stack_top
    .rept 44
    .word fault
    .endr
    .word alarm                  /* 16 + 29 */
    .rept 22
    .word fault
    .endr

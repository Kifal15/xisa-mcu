/* Native stack switch of the coroutine runtime (one part per ISA, assembled by GCC).
 *
 *   void xc_enter(Ctx *c, void (*body)(Ctx *), void **save);
 *       call body(c); returns when body returns or when xc_leave(save) is called.
 *   void xc_leave(void **save);
 *       drop every native frame above xc_enter and return to its caller.
 *
 * While a task runs, coroutine calls nest on the native stack like ordinary calls.
 * That stack never holds state a suspended task needs (see xcoro.hpp), so leaving
 * costs the same at any depth: restore the stack pointer and callee-saved registers. */
#if defined(__riscv)
    .section .text.xswitch, "ax"
    .globl xc_enter, xc_leave
    .p2align 2
xc_enter:
    addi sp, sp, -64
    sw ra, 0(sp); sw s0, 4(sp); sw s1, 8(sp); sw s2, 12(sp); sw s3, 16(sp); sw s4, 20(sp); sw s5, 24(sp)
    sw s6, 28(sp); sw s7, 32(sp); sw s8, 36(sp); sw s9, 40(sp); sw s10, 44(sp); sw s11, 48(sp)
    sw sp, 0(a2)
    jalr a1
1:  lw ra, 0(sp); lw s0, 4(sp); lw s1, 8(sp); lw s2, 12(sp); lw s3, 16(sp); lw s4, 20(sp); lw s5, 24(sp)
    lw s6, 28(sp); lw s7, 32(sp); lw s8, 36(sp); lw s9, 40(sp); lw s10, 44(sp); lw s11, 48(sp)
    addi sp, sp, 64
    ret
    .p2align 2
xc_leave:
    lw sp, 0(a0)
    j 1b
#else
    .syntax unified
    .thumb
    .section .text.xswitch, "ax", %progbits
    .globl xc_enter
    .globl xc_leave
    .p2align 2
    .type xc_enter, %function
    .thumb_func
xc_enter:
    push {r3-r11, lr}
    vpush {d8-d15}
    mov r3, sp
    str r3, [r2]
    blx r1
1:  vpop {d8-d15}
    pop {r3-r11, pc}
    .p2align 2
    .type xc_leave, %function
    .thumb_func
xc_leave:
    ldr r3, [r0]
    mov sp, r3
    b 1b
#endif

/* Entry of a RISC-V payload. Core 1: entered from the bootrom, never returns.
 * Core 0 (two RISC-V cores): called by the host, returns through xh_exit. */
#include "xh.h"
#define SIO_BASE 0xD0000000
#define FRAME 80
    .section .start, "ax"
    .option norelax
    .globl _start
_start:
    csrci mstatus, 8             /* interrupts off */
    csrr t0, mhartid
    bnez t0, 1f
    addi sp, sp, -FRAME          /* core 0: keep the host's state */
    sw ra, 0(sp); sw s0, 4(sp); sw s1, 8(sp); sw s2, 12(sp); sw s3, 16(sp); sw s4, 20(sp); sw s5, 24(sp)
    sw s6, 28(sp); sw s7, 32(sp); sw s8, 36(sp); sw s9, 40(sp); sw s10, 44(sp); sw s11, 48(sp)
    csrr t0, mtvec
    csrr t1, mie
    sw t0, 52(sp); sw t1, 56(sp)
    li t0, XH_BASE
    sw sp, XH_HOST_SP(t0)
1:  la sp, __stack_top
    la t0, trap
    csrw mtvec, t0               /* one entry for everything */
    li t0, SIO_BASE
    li t1, -1
    sw t1, 0x1BC(t0)             /* MTIMECMPH = ~0: alarm off */
    li t0, 0x80
    csrw mie, t0                 /* only the machine timer interrupt */
    la t1, __bss_start
    la t2, __bss_end
2:  bgeu t1, t2, 3f
    sw zero, 0(t1)
    addi t1, t1, 4
    j 2b
3:  csrsi mstatus, 8
    call main
4:  j 4b

    .text
    .globl xh_exit
xh_exit:
    csrci mstatus, 8
    li t0, XH_BASE
    lw sp, XH_HOST_SP(t0)
    lw t0, 52(sp); lw t1, 56(sp)
    csrw mtvec, t0
    csrw mie, t1
    lw ra, 0(sp); lw s0, 4(sp); lw s1, 8(sp); lw s2, 12(sp); lw s3, 16(sp); lw s4, 20(sp); lw s5, 24(sp)
    lw s6, 28(sp); lw s7, 32(sp); lw s8, 36(sp); lw s9, 40(sp); lw s10, 44(sp); lw s11, 48(sp)
    addi sp, sp, FRAME
    ret

    .balign 4
trap:
    addi sp, sp, -16
    sw t0, 0(sp); sw t1, 4(sp); sw t2, 8(sp); sw t3, 12(sp)
    csrr t0, mcause
    li t1, 0x80000007
    bne t0, t1, fault
    li t0, SIO_BASE
    li t1, -1
    sw t1, 0x1BC(t0)
    lw t2, 0(t0)                 /* SIO CPUID */
    li t0, XH_BASE
    sh2add t0, t2, t0
    lw t1, XH_FLAG(t0)
    beqz t1, 1f
    sw zero, XH_FLAG(t0)
    li t2, 1
    sw t2, 0(t1)
1:  lw t0, 0(sp); lw t1, 4(sp); lw t2, 8(sp); lw t3, 12(sp)
    addi sp, sp, 16
    mret
fault:                           /* record it and stop; the watchdog resets the chip and the host reports it */
    csrr t2, mhartid
    slli t2, t2, 4
    li t1, XH_BASE
    add t1, t1, t2
    sw t0, XH_FAULT(t1)
    csrr t0, mepc
    sw t0, XH_FAULT+4(t1)
    csrr t0, mtval
    sw t0, XH_FAULT+8(t1)
    li t0, 1
    sw t0, XH_FAULT+12(t1)
2:  j 2b

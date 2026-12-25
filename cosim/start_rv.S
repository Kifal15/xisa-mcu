    .section .start, "ax"
    .globl _start
_start: la sp, __stack_top
#ifdef XC_DMR
    call early                   /* write protection first: from here on this core can only damage itself */
#endif
    la t1, __bss_start
    la t2, __bss_end
1:  bgeu t1, t2, 2f
    sw zero, 0(t1)
    addi t1, t1, 4
    j 1b
2:  call main
3:  j 3b

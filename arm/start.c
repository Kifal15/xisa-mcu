#include <stdint.h>
extern uint32_t _sidata, _sdata, _edata, _sbss, _ebss, _estack;
int main(void);
void reset_handler(void) {
    *(volatile uint32_t *)0xE000ED88u |= (0xFu << 20);   /* enable FPU (CP10/CP11) */
    __asm__ volatile("dsb\n isb" ::: "memory");
    uint32_t *s = &_sidata, *d = &_sdata;
    while (d < &_edata) *d++ = *s++;
    for (d = &_sbss; d < &_ebss; ) *d++ = 0;
    main();
    for (;;) __asm__ volatile("wfi");
}
static void fault(void) { for (;;) { } }
__attribute__((section(".vectors"), used))
const void *vectors[16] = {
    &_estack, reset_handler, fault, fault, fault, fault, fault, 0,
    0, 0, 0, fault, fault, 0, fault, fault,
};

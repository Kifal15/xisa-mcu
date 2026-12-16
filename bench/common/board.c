/* Embench board support shared by all three measurement targets.
 *   PLAT_H3TB        Hazard3 RTL (Verilator) testbench, RP2350 configuration
 *   PLAT_PICOEM_ARM  picoem RP2350 emulator, Cortex-M33 core 0
 *   PLAT_PICOEM_RV   picoem RP2350 emulator, Hazard3 core 0 (cross-check)
 * Cycles are read by the firmware itself from the architectural counter
 * (mcycle on RISC-V, DWT->CYCCNT on Arm) around the timed region only. */
#include <stdint.h>
#include "support.h"
#include "xb_result.h"

static inline uint32_t cyc_read(void) {
#if defined(__riscv)
    uint32_t v; __asm__ volatile("csrr %0, mcycle" : "=r"(v)); return v;
#else
    return *(volatile uint32_t *)0xE0001004u;          /* DWT_CYCCNT */
#endif
}

#if defined(PLAT_H3TB)
#define IO_BASE 0xc0000000u
static void plat_putc(char c) { *(volatile uint32_t *)(IO_BASE + 0) = (uint32_t)c; }
#else
static void plat_putc(char c) { (void)c; }              /* host reads RESULT */
#endif

static void plat_puts(const char *s) { while (*s) plat_putc(*s++); }
static void plat_hex(uint32_t v) {
    for (int i = 28; i >= 0; i -= 4) plat_putc("0123456789abcdef"[(v >> i) & 15]);
}

static uint32_t t0;

void initialise_board(void) {
    XB_RESULT->magic = 0; XB_RESULT->done = 0; XB_RESULT->verify_ok = 1; XB_RESULT->nextra = 0;
#if defined(__riscv)
    __asm__ volatile("csrw 0x320, zero");               /* mcountinhibit = 0 */
#elif defined(__arm__)
    *(volatile uint32_t *)0xE000EDFCu |= (1u << 24);   /* DEMCR.TRCENA */
    *(volatile uint32_t *)0xE0001004u = 0;             /* CYCCNT = 0 */
    *(volatile uint32_t *)0xE0001000u |= 1u;           /* DWT_CTRL.CYCCNTENA */
#endif
    __asm__ volatile("" ::: "memory");
}

void __attribute__((noinline)) start_trigger(void) {
    __asm__ volatile("" ::: "memory");
    t0 = cyc_read();
    __asm__ volatile("" ::: "memory");
}

void __attribute__((noinline)) stop_trigger(void) {
    __asm__ volatile("" ::: "memory");
    uint32_t t1 = cyc_read();
    __asm__ volatile("" ::: "memory");
    XB_RESULT->cycles = t1 - t0;
}

/* Called from crt0 after main returns. */
void xb_finish(int rc) {
    XB_RESULT->verify_ok = XB_RESULT->verify_ok && (rc == 0);
    rc = XB_RESULT->verify_ok ? 0 : 1;
    XB_RESULT->magic = XB_MAGIC;
    XB_RESULT->done = 1;
    plat_puts("XB cycles=0x"); plat_hex(XB_RESULT->cycles);
    plat_puts(" ok="); plat_putc(rc == 0 ? '1' : '0');
    for (uint32_t i = 0; i < XB_RESULT->nextra && i < 11; i++) { plat_puts(" 0x"); plat_hex(XB_RESULT->extra[i]); }
    plat_putc('\n');
#if defined(PLAT_H3TB)
    *(volatile uint32_t *)(IO_BASE + 8) = (uint32_t)rc;   /* IO_EXIT */
#endif
    for (;;) { }
}

/* Minimal syscall stubs for the C library (no OS). */
#include <stddef.h>
extern char __heap_start[], __heap_end[];
static char *heap_ptr;
void *_sbrk(ptrdiff_t inc) {
    if (!heap_ptr) heap_ptr = __heap_start;
    if (heap_ptr + inc > __heap_end) return (void *)-1;
    char *p = heap_ptr; heap_ptr += inc; return p;
}
void *sbrk(ptrdiff_t inc) { return _sbrk(inc); }
void _exit(int rc) { xb_finish(rc); for (;;) { } }

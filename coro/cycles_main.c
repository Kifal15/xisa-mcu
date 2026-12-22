/* Cycle cost of coroutine tasks and of migration, one task kind per image.
 * Built for the Hazard3 RTL testbench and for the Cortex-M33 timing model.
 * On a single core the "other ISA" is emulated by rewriting the header of the
 * frame about to be resumed so that it looks foreign: its code pointers then
 * point into fake_code[], which holds the function index one word before the
 * entry, exactly as real foreign code does. The real fix-up path runs.
 * extra[]: 0 task cycles, uninterrupted   1 result   2 trampoline steps with yield on
 *          3 longest step (cycles)        4 release  5 acquire  6 fix-up  (x100, averages)
 *          7 max depth  8 arena bytes     9 result after migrating at every step
 *          10 empty timer read x100 (already subtracted) */
#include "xc_layout.h"
#include "xb_result.h"
#ifndef KIND
#define KIND 0
#endif
void initialise_board(void);
static inline uint32_t cyc(void) {
#if defined(__riscv)
    uint32_t v; __asm__ volatile("csrr %0, mcycle" : "=r"(v)); return v;
#else
    return *(volatile uint32_t *)0xE0001004u;
#endif
}
static xc_ctx_t T; static uint8_t arena[0x1000] __attribute__((aligned(16))), buf[0x4000] __attribute__((aligned(16)));
int main(void) {
    initialise_board();
#ifdef XC_PLAIN
    uint32_t a = cyc(); uint32_t r = xc_plain_run(&T, KIND, buf); uint32_t b = cyc();
    XB_RESULT->extra[0] = b - a; XB_RESULT->extra[1] = r; XB_RESULT->nextra = 2;
#else
    extern const uint32_t xc_fn_table[]; void xc_fixup(void *f, xc_ctx_t *c);
    static uint32_t fake[2 * 64] __attribute__((aligned(4)));
    for (uint32_t i = 0; i < 64; i++) fake[2 * i] = i;
    xc_spawn(&T, KIND, arena, sizeof arena, buf);
    uint32_t a = cyc(); xc_run(&T); uint32_t b = cyc();
    XB_RESULT->extra[0] = b - a; XB_RESULT->extra[1] = T.result;
    XB_RESULT->extra[7] = T.max_depth; XB_RESULT->extra[8] = T.max_bytes;
    xc_spawn(&T, KIND, arena, sizeof arena, buf); T.yield = 1;
    uint32_t steps = 0, worst = 0, rel = 0, acq = 0, fix = 0, alive;
    uint32_t e0 = cyc(), e1 = cyc(), empty = e1 - e0;
    do {
        uint32_t t0 = cyc(); alive = (uint32_t)xc_step(&T); uint32_t t1 = cyc();
        steps++; if (t1 - t0 > worst) worst = t1 - t0;
        if (!alive) break;
        uint32_t *f = (uint32_t *)T.leaf;
        T.owner = 0; T.state = 2;
        uint32_t c0 = cyc(); xc_release(&T, 1); uint32_t c1 = cyc(); (void)xc_acquire(&T, 1); uint32_t c2 = cyc();
        for (int k = 0; k < 2; k++) f[k] = (uint32_t)(uintptr_t)&fake[2 * *(uint32_t *)((f[k] & ~1u) - 4u) + 1];
        uint32_t c3 = cyc(); xc_fixup(f, &T); uint32_t c4 = cyc();
        rel += c1 - c0 - empty; acq += c2 - c1 - empty; fix += c4 - c3 - empty;
        for (int k = 0; k < 2; k++) f[k] = (uint32_t)(uintptr_t)&fake[2 * *(uint32_t *)((f[k] & ~1u) - 4u) + 1];
    } while (1);
    uint32_t n = steps - 1;
    XB_RESULT->extra[2] = steps; XB_RESULT->extra[3] = worst;
    XB_RESULT->extra[4] = (uint32_t)((uint64_t)rel * 100 / n); XB_RESULT->extra[5] = (uint32_t)((uint64_t)acq * 100 / n);
    XB_RESULT->extra[6] = (uint32_t)((uint64_t)fix * 100 / n); XB_RESULT->extra[9] = T.result;
    XB_RESULT->extra[10] = empty * 100; XB_RESULT->nextra = 11;
#endif
    return 0;
}

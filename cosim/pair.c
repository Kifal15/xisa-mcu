/* Two identical cores, the alternative to a mixed pair. Tasks are ordinary
 * functions: no coroutines, no safe points, no runtime. Core 0 first times every
 * task alone, then both cores run the best static assignment for those times.
 * Built once per core with -DME=0 / -DME=1, for either ISA. */
#include "../coro/xworker.h"
#include "xc_ref.h"
#define CHAROUT (*(volatile uint32_t *)0x20081ff8u)
#define DONE    (*(volatile uint32_t *)0x20081ff4u)
typedef struct { volatile uint32_t phase, mask, ok, start, end[2]; } pair_t;
#define P ((pair_t *)XISA_SHARED_BASE)
uint32_t xc_plain_run(xc_ctx_t *c, int kind, uint8_t *buf);
static xc_ctx_t ctx;
static uint32_t one(int k) { uint32_t a = xs_now(); if (xc_plain_run(&ctx, k, (uint8_t *)XC_BUF(k)) != xc_ref[k]) P->ok = 0; return xs_now() - a; }
static void share(void) { for (int k = 0; k < XC_NTASK; k++) if (((P->mask >> k) & 1u) == ME) one(k); xisa_fence(); P->end[ME] = xs_now(); }
#if ME == 0
static void pc(char c) { while (CHAROUT) { } CHAROUT = (uint32_t)(uint8_t)c | 0x100u; }
static void ps(const char *s) { while (*s) pc(*s++); }
static void pd(uint32_t v) { char b[11]; int i = 10; b[i] = 0; do { b[--i] = (char)('0' + v % 10); v /= 10; } while (v); ps(b + i); }
int main(void) {
    uint32_t t[XC_NTASK], best = 0xFFFFFFFFu; P->ok = 1; P->end[1] = 0;
    for (int k = 0; k < XC_NTASK; k++) { t[k] = one(k); ps("pair-task "); ps(xc_name(k)); ps(" "); pd(t[k]); ps("\n"); }
    for (uint32_t m = 0; m < (1u << XC_NTASK); m++) { uint32_t s[2] = {0, 0}; for (int k = 0; k < XC_NTASK; k++) s[(m >> k) & 1u] += t[k]; uint32_t w = s[0] > s[1] ? s[0] : s[1]; if (w < best) { best = w; P->mask = m; } }
    P->start = xs_now(); xisa_fence(); P->phase = 0x60; share(); while (!P->end[1]) { }
    ps("pair-static "); pd((P->end[0] > P->end[1] ? P->end[0] : P->end[1]) - P->start); ps(" planned "); pd(best);
    ps(P->ok ? "\nPAIR OK\n" : "\nPAIR MISMATCH\n"); while (CHAROUT) { } DONE = 0x444F4E45u; for (;;) { }
}
#else
int main(void) { while (P->phase != 0x60) { for (volatile int d = 0; d < 20; d++) { } } xisa_fence(); share(); for (;;) { } }
#endif

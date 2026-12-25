/* Two identical cores, the alternative to a mixed pair. Tasks are ordinary
 * functions: no coroutines, no safe points, no runtime. Core 0 first times every
 * task alone, then both cores run the best static assignment for those times.
 * Built once per core with -DME=0 / -DME=1, for either ISA. With -DPAIR_TWO the image
 * holds the tasks compiled in two ways and each task uses the faster one. */
#include "../coro/xworker.h"
#include "xc_ref.h"
#ifndef PAIR_DEBUG
#define PAIR_DEBUG
#endif
#ifndef XC_PLATFORM
#include "plat_cosim.h"
#endif
typedef struct { volatile uint32_t phase, mask, second, ok, start, end[2], ready, checked; } pair_t;
#define P ((pair_t *)XISA_SHARED_BASE)
#ifdef XC_EMBENCH                        /* cosim/embench: reset and check are not part of the timed work */
#include "embench/emb.h"
#define xc_name(k) emb[k].name
static int res[XC_NTASK];
static void prep(int k) { emb_reset(k); }
static void run(int k) { res[k] = emb[k].body(emb[k].reps); }
static void check(int k) { if (!emb[k].verify(res[k]) || res[k] != xc_ref[k]) P->ok &= ~(1u << (k + 1)); }
static uint32_t one(int k) { prep(k); uint32_t a = xs_now(); run(k); a = xs_now() - a; check(k); return a; }
#else
uint32_t xc_plain_run(xc_ctx_t *c, int kind, uint8_t *buf), xc_plain_run2(xc_ctx_t *c, int kind, uint8_t *buf);
static xc_ctx_t ctx;
#ifndef PAIR_TWO
#define xc_plain_run2 xc_plain_run
#endif
#define emb_core_init() ((void)0)
static void prep(int k) { (void)k; }
static void check(int k) { (void)k; }
static uint32_t one(int k) {
    uint32_t a = xs_now(), r = (P->second >> k) & 1u ? xc_plain_run2(&ctx, k, (uint8_t *)XC_BUF(k)) : xc_plain_run(&ctx, k, (uint8_t *)XC_BUF(k));
    if (r != xc_ref[k]) P->ok &= ~(1u << (k + 1));
    return xs_now() - a;
}
#define run(k) one(k)
#endif
static void mine(void (*f)(int)) { for (int k = 0; k < XC_NTASK; k++) if (((P->mask >> k) & 1u) == ME) f(k); }
static void share(void) { for (int k = 0; k < XC_NTASK; k++) if (((P->mask >> k) & 1u) == ME) run(k); xisa_fence(); P->end[ME] = xs_now(); }
#if ME == 0
static void ps(const char *s) { while (*s) pc(*s++); }
static void pd(uint32_t v) { char b[11]; int i = 10; b[i] = 0; do { b[--i] = (char)('0' + v % 10); v /= 10; } while (v); ps(b + i); }
int main(void) {
    uint32_t t[XC_NTASK], best = 0xFFFFFFFFu; emb_core_init(); P->ok = ~0u; P->end[1] = P->ready = P->checked = P->second = 0;
    for (int k = 0; k < XC_NTASK; k++) { t[k] = one(k);
#ifdef PAIR_TWO
        P->second |= 1u << k; uint32_t u = one(k); if (u < t[k]) t[k] = u; else P->second &= ~(1u << k);
#endif
        ps("pair-task "); ps(xc_name(k)); ps(" "); pd(t[k]); ps("\n"); }
    for (uint32_t m = 0; m < (1u << XC_NTASK); m++) { uint32_t s[2] = {0, 0}; for (int k = 0; k < XC_NTASK; k++) s[(m >> k) & 1u] += t[k]; uint32_t w = s[0] > s[1] ? s[0] : s[1]; if (w < best) { best = w; P->mask = m; } }
    xisa_fence(); P->phase = 0x5F; mine(prep); while (!P->ready) { }
    P->start = xs_now(); xisa_fence(); P->phase = 0x60; share(); mine(check); while (!P->checked) { }
    ps("pair-static "); pd((P->end[0] > P->end[1] ? P->end[0] : P->end[1]) - P->start); ps(" planned "); pd(best);
    for (int k = 0; k < XC_NTASK; k++) if (!((P->ok >> (k + 1)) & 1u)) { ps(" wrong: "); ps(xc_name(k)); PAIR_DEBUG }
    ps(P->ok == ~0u ? "\nPAIR OK\n" : "\nPAIR MISMATCH\n"); plat_exit();
}
#else
static void await(uint32_t ph) { while (P->phase != ph) { for (volatile int d = 0; d < 20; d++) { } } xisa_fence(); }
int main(void) { emb_core_init(); await(0x5F); mine(prep); xisa_fence(); P->ready = 1; await(0x60); share(); mine(check); xisa_fence(); P->checked = 1; for (;;) { } }
#endif

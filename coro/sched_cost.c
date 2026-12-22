/* Cycles for one LAM+ decision (lock + pick + unlock) with n live tasks. */
#include "xsched.h"
#include "xb_result.h"
void initialise_board(void);
static inline uint32_t cyc(void) {
#if defined(__riscv)
    uint32_t v; __asm__ volatile("csrr %0, mcycle" : "=r"(v)); return v;
#else
    return *(volatile uint32_t *)0xE0001004u;
#endif
}
static xsched_t S; volatile int sink; static uint32_t bud;
int main(void) {
    initialise_board(); uint32_t k = 0, seed = 7;
    for (uint32_t n = 2; n <= 8; n += 2) {
        uint32_t sum = 0, worst = 0;
        for (int it = 0; it < 64; it++) {
            S.n = n; S.done_mask = 0; S.running[1] = 1u + (uint32_t)it % n;
            for (uint32_t i = 0; i < n; i++) { seed = seed * 1664525u + 1013904223u; S.rem[i] = 20 + (seed >> 26); S.cpp[i][0] = 160000 + (seed >> 14 & 0xFFFF); S.cpp[i][1] = i == 1 ? S.cpp[i][0] * 7 : 130000 + (seed >> 8 & 0xFFFF); }
            uint32_t a = cyc(); xs_lock(&S, 0); sink = xs_pick(&S, 0, 100000, &bud); xs_unlock(&S, 0); uint32_t d = cyc() - a;
            sum += d; if (d > worst) worst = d;
        }
        XB_RESULT->extra[k++] = sum / 64; XB_RESULT->extra[k++] = worst;
    }
    XB_RESULT->nextra = k; return 0;
}

/* Cycles for one scheduling decision (lock + plan + unlock) with n live tasks,
 * using the progress clock as in the experiments. Each state has random time
 * curves and progress; every fourth state has one task so long that the planner
 * must take its slow path (the search for a schedule without overlap). */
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
static xsched_t S; volatile int sink; static uint32_t bud, done[XS_MAX], seed = 7;
static uint32_t rnd(uint32_t lo, uint32_t hi) { seed = seed * 1664525u + 1013904223u; return lo + (seed >> 12) % (hi - lo); }
int main(void) {
    initialise_board(); uint32_t k = 0;
    for (uint32_t n = 2; n <= 8; n += 2) {
        uint32_t sum = 0, worst = 0;
        for (int it = 0; it < 64; it++) {
            S.n = n; S.done_mask = 0; S.profiled = 1; S.running[1] = 1u + (uint32_t)it % n;
            for (uint32_t i = 0; i < n; i++) {
                S.total[i] = rnd(30, 400); done[i] = rnd(0, S.total[i]); S.at[i] = &done[i];
                uint32_t step = rnd(1500, 7500), ratio = i == 1 ? 1200 : rnd(70, 120);      /* cycles/16 per sixteenth; one float task */
                if (i == 0 && (it & 3) == 0) { step *= 12; ratio = 100; done[i] = 0; }
                for (uint32_t c = 0; c < 2; c++) for (uint32_t j = 1; j < 18; j++) { uint32_t d = rnd(step / 2, step * 3 / 2); S.cum[i][c][j] = S.cum[i][c][j - 1] + (c ? d * ratio / 100 : d); }
            }
            uint32_t a = cyc(); xs_lock(&S, 0); sink = xs_pick(&S, 0, 100000, &bud); xs_unlock(&S, 0); uint32_t d = cyc() - a;
            sum += d; if (d > worst) worst = d;
        }
        XB_RESULT->extra[k++] = sum / 64; XB_RESULT->extra[k++] = worst;
    }
    XB_RESULT->nextra = k; return 0;
}

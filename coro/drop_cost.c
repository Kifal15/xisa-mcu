/* Cycles to start a trampoline and to leave it with n native frames on the stack
 * (xswitch.S). extra[]: enter, leave from depth 1, 8 and 32. */
#include "xc_layout.h"
#include "xb_result.h"
void initialise_board(void); void xc_enter(xc_ctx_t *, void (*)(xc_ctx_t *), void **); void xc_yield(xc_ctx_t *, void *);
static inline uint32_t cyc(void) {
#if defined(__riscv)
    uint32_t v; __asm__ volatile("csrr %0, mcycle" : "=r"(v)); return v;
#else
    return *(volatile uint32_t *)0xE0001004u;
#endif
}
static xc_ctx_t T; static volatile uint32_t t_in, t_out; static int depth;
static __attribute__((noinline)) void nest(int d) { if (d > 1) { nest(d - 1); __asm__ volatile(""); } else { t_out = cyc(); xc_yield(&T, &T); } }
static void body(xc_ctx_t *c) { (void)c; t_in = cyc(); nest(depth); }
int main(void) {
    static const int D[3] = { 1, 8, 32 }; uint32_t e0 = cyc(), empty = cyc() - e0; initialise_board(); T.yield = 1;
    for (int r = 0; r < 2; r++) for (int i = 0; i < 3; i++) {
        depth = D[i]; uint32_t a = cyc(); xc_enter(&T, body, &T.native); uint32_t b = cyc();
        XB_RESULT->extra[0] = t_in - a - empty; XB_RESULT->extra[1 + i] = b - t_out - empty;
    }
    XB_RESULT->nextra = 4; return 0;
}

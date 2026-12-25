/* Arm image: spawns coroutine tasks, runs its share, checks every result
 * against the host reference (xc_ref.h, generated from the plain C++ build). */
#include "xworker.h"
#include "xc_ref.h"
#define U 0x40070000u
static const char *const PN[4] = { "single ISA", "migrate at EVERY suspension", "random migration", "migrate after 1 to 32 safe points (nested native calls)" };
static uint32_t npoints[XC_NTASK];
int main(void) {
    uart_init(U);
    xc_shared_t *x = XCS; uint8_t *raw = (uint8_t *)x;
    for (uint32_t i = 0; i < sizeof *x; i++) raw[i] = 0;
    xisa_fence(); x->magic = XISA_MAGIC; while (!x->rv_ready) { }
    int ok = 1; uint32_t total = 0;
    for (int run = 0; run < 5; run++) {          /* 0 Arm only, 1 RISC-V only, 2 every, 3 random, 4 nested */
        uint32_t pol = run < 2 ? 0u : (uint32_t)run - 1u;
        x->ntask = 0; x->policy = pol; xisa_fence();
        for (int k = 0; k < XC_NTASK; k++) {
            xc_spawn(&x->t[k], k, XC_ARENA(k), 0x1000, XC_BUF(k));   /* frames always created on Arm */
            x->t[k].owner = run == 1 ? 1u : (run == 0 ? 0u : (uint32_t)k & 1u);
            xisa_fence(); x->t[k].state = XC_READY_;
        }
        xisa_fence(); x->ntask = XC_NTASK;
        for (int left = 1; left;) {
            left = 0;
            for (int k = 0; k < XC_NTASK; k++) {
                if (xc_acquire(&x->t[k], 0)) xc_slice(&x->t[k], 0, pol);
                if (x->t[k].state != XC_DONE_) left = 1;
            }
        }
        xisa_fence();
        uart_puts(U, "\r\n[M33] "); uart_puts(U, run == 1 ? "single ISA (RISC-V)" : PN[pol]); uart_puts(U, "\r\n");
        for (int k = 0; k < XC_NTASK; k++) {
            xc_ctx_t *t = &x->t[k]; int m = t->result == xc_ref[k] && t->sp == t->base; ok &= m; total += t->migrations;
            uart_puts(U, "  "); uart_puts(U, xc_name(k)); uart_hex(U, t->result);
            uart_puts(U, " migrations="); uart_dec(U, t->migrations); uart_puts(U, " fixups="); uart_dec(U, t->fixups);
            uart_puts(U, " maxdepth="); uart_dec(U, t->max_depth); uart_puts(U, " arena="); uart_dec(U, t->max_bytes);
            uart_puts(U, m ? "B OK\r\n" : "B MISMATCH\r\n");
            if (run == 0) npoints[k] = t->points;
        }
    }
    /* LAM+ scheduler: both cores pull work, speeds are learned as they run. */
    xsched_t *s = XSS; uint8_t *q = (uint8_t *)s; for (uint32_t i = 0; i < sizeof *s; i++) q[i] = 0;
    x->ntask = 0; xs_timer_init();
    for (int k = 0; k < XC_NTASK; k++) { xc_spawn(&x->t[k], k, XC_ARENA(k), 0x1000, XC_BUF(k)); s->rem[k] = npoints[k]; s->last[k] = 2; }
    s->n = XC_NTASK; xisa_fence(); x->policy = 9; xs_worker(); xisa_fence();
    while (x->rv_ready != 2) { }
    uart_puts(U, "\r\n[M33] LAM+ scheduler, both cores\r\n");
    for (int k = 0; k < XC_NTASK; k++) {
        xc_ctx_t *t = &x->t[k]; int m = t->result == xc_ref[k] && t->sp == t->base; ok &= m; total += t->migrations;
        uart_puts(U, "  "); uart_puts(U, xc_name(k)); uart_hex(U, t->result); uart_puts(U, " migrations="); uart_dec(U, t->migrations);
        uart_puts(U, " learned ticks/point x16 arm="); uart_dec(U, s->cpp[k][0]); uart_puts(U, " rv="); uart_dec(U, s->cpp[k][1]);
        uart_puts(U, m ? " OK\r\n" : " MISMATCH\r\n");
    }
    uart_puts(U, "  decisions="); uart_dec(U, s->decisions); uart_puts(U, "\r\n");
    uart_puts(U, "\r\n[M33] total migrations "); uart_dec(U, total);
    uart_puts(U, ok ? "  COROUTINE MIGRATION: ALL MATCH HOST REFERENCE\r\n" : "  COROUTINE MIGRATION: FAILURE\r\n");
    x->stop = 1; return 0;
}

/* Smoke test for mixed mode: proves that an Arm core and a RISC-V core run at the
 * same time and share memory, clock, alarms and a lock. Built once per core.
 * The Arm core (core 0) leads; the RISC-V core (core 1) follows S->phase. */
#include "../../coro/xworker.h"
#define ROUNDS 20000u
#define ALARMS 500u
#define INCS   100000u
typedef struct {
    volatile uint32_t phase, ack, id[2][4], turn, stamp, sum[2], lo[2], hi[2], back[2], late_lo[2], late_hi[2], past[2], cancelled[2], count, acount;
} sm_t;
#define S  ((sm_t *)(XISA_SHARED_BASE + 0x2000u))
#define ME XS_SELF
static void ids(void) {
    S->id[ME][0] = SIO_CPUID;
#if defined(__arm__)
    S->id[ME][1] = *(volatile uint32_t *)0xE000ED00u;                        /* CPUID */
#else
    uint32_t v; __asm__("csrr %0, misa" : "=r"(v)); S->id[ME][1] = v; __asm__("csrr %0, marchid" : "=r"(v)); S->id[ME][2] = v; __asm__("csrr %0, mimpid" : "=r"(v)); S->id[ME][3] = v;
#endif
}
/* Hand a word back and forth; the receiver also checks that the clock never runs backwards between the cores. */
static void pingpong(void) {
    for (uint32_t i = ME; i < 2u * ROUNDS; i += 2) {
        while (S->turn != i) { }
        uint32_t d = xs_now() - S->stamp; xisa_fence();
        if (i) { if ((int32_t)d < 0) S->back[ME]++; else { S->sum[ME] += d; if (d < S->lo[ME]) S->lo[ME] = d; if (d > S->hi[ME]) S->hi[ME] = d; } }
        S->stamp = xs_now(); xisa_fence(); S->turn = i + 1;
    }
}
static void alarms(void) {
    volatile uint32_t f;
    for (uint32_t i = 0; i < ALARMS; i++) {
        f = 0; uint32_t w = xs_now() + 300u + i; xs_alarm(&f, w); while (!f) { }
        uint32_t d = xs_now() - w; if (d < S->late_lo[ME]) S->late_lo[ME] = d; if (d > S->late_hi[ME]) S->late_hi[ME] = d;
    }
    f = 0; uint32_t a = xs_now(); xs_alarm(&f, a - 50u); while (!f && xs_now() - a < 100000u) { } S->past[ME] = f;     /* already due: must fire at once */
    f = 0; a = xs_now(); xs_alarm(&f, a + 2000u); xs_alarm(0, 0); while (xs_now() - a < 6000u) { } S->cancelled[ME] = !f;
}
static void locked(void) { for (uint32_t i = 0; i < INCS; i++) { xs_lock(XSS, ME); S->count = S->count + 1; xs_unlock(XSS, ME); } }
static void atomics(void) { for (uint32_t i = 0; i < INCS; i++) __atomic_fetch_add(&S->acount, 1u, __ATOMIC_RELAXED); }
static void body(uint32_t p) { if (p == 1) ids(); else if (p == 2) pingpong(); else if (p == 3) alarms(); else if (p == 4) locked(); else if (p == 5) atomics(); }
#if defined(__arm__)
static void ps(const char *s) { while (*s) pc(*s++); }
static void pd(uint32_t v) { char b[11]; int i = 10; b[i] = 0; do { b[--i] = (char)('0' + v % 10); v /= 10; } while (v); ps(b + i); }
static void ph(uint32_t v) { ps("0x"); for (int i = 28; i >= 0; i -= 4) pc("0123456789abcdef"[(v >> i) & 15u]); }
static uint32_t go(uint32_t p) { S->ack = 0; xisa_fence(); uint32_t t = xs_now(); S->phase = p; body(p); while (S->ack != p) { } return xs_now() - t; }
static int row(int ok) { ps(ok ? " ok\n" : " FAILED\n"); return ok; }
int main(void) {
    int ok = 1; S->lo[0] = S->lo[1] = S->late_lo[0] = S->late_lo[1] = ~0u; S->turn = ~0u;
    go(1);
    ps("smoke core0 arm cpuid "); ph(S->id[0][1]); ps(" sio "); pd(S->id[0][0]); ok &= row(S->id[0][0] == 0 && (S->id[0][1] & 0xFF00FFF0u) == 0x4100D210u);
    ps("smoke core1 riscv misa "); ph(S->id[1][1]); ps(" marchid "); ph(S->id[1][2]); ps(" mimpid "); ph(S->id[1][3]); ps(" sio "); pd(S->id[1][0]); ok &= row(S->id[1][0] == 1 && S->id[1][1] >> 30 == 1u);
    S->turn = 0; go(2);
    for (uint32_t c = 0; c < 2; c++) { ps(c ? "smoke message arm->rv avg " : "smoke message rv->arm avg "); pd(S->sum[c] / (ROUNDS - (c ? 0u : 1u))); ps(" min "); pd(S->lo[c]); ps(" max "); pd(S->hi[c]); ps(" clock-went-back "); pd(S->back[c]); ok &= row(!S->back[c]); }
    go(3);
    for (uint32_t c = 0; c < 2; c++) { ps(c ? "smoke alarm rv late min " : "smoke alarm arm late min "); pd(S->late_lo[c]); ps(" max "); pd(S->late_hi[c]); ps(" past "); pd(S->past[c]); ps(" cancel "); pd(S->cancelled[c]); ok &= row(S->late_hi[c] < 2000u && S->past[c] && S->cancelled[c]); }
    uint32_t t = go(4); ps("smoke lock count "); pd(S->count); ps(" of "); pd(2u * INCS); ps(" cycles-each "); pd(t / (2u * INCS)); ok &= row(S->count == 2u * INCS);
    t = go(5); ps("smoke atomics ldrex+amoadd count "); pd(S->acount); ps(" of "); pd(2u * INCS); ps(" cycles-each "); pd(t / (2u * INCS)); ok &= row(S->acount == 2u * INCS);
    ps(ok ? "SMOKE OK\n" : "SMOKE FAILED\n"); plat_exit(); return 0;
}
#else
int main(void) { uint32_t seen = 0; for (;;) { uint32_t p = S->phase; if (p == seen) continue; xisa_fence(); body(p); xisa_fence(); seen = p; S->ack = p; } }
#endif

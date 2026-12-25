/* Co-simulation firmware (one source, built for both cores).
 * The Arm core coordinates; the RISC-V core follows XG->phase. */
#include "../coro/xworker.h"
#include "xc_ref.h"
#ifdef XC_EMBENCH                        /* cosim/embench: data reset before every run, the program's own check after it */
#include "embench/fw_emb.h"
#else
#define TASK_INIT() ((void)0)
#define TASK_RESET(k) ((void)0)
#define TASK_OK(k) (XCS->t[k].result == xc_ref[k])
#define TASK_SCAN(k) ((void)0)
#define TASK_SCAN_REPORT() ((void)0)
#endif
#define NOW()   xs_now()
#ifndef XC_PLATFORM
#include "plat_cosim.h"
#endif
extern const char __xc_text_start[], __xc_text_end[]; void xc_fixup(void *f, xc_ctx_t *c);
enum { PH_IDLE = 0, PH_ALONE, PH_PING, PH_MIX, PH_LAM, PH_STATIC, PH_CURVE, PH_FIFO, PH_DEEP, PH_STOP = 99 };
typedef struct { volatile uint32_t phase, ack, k, stamp, tcyc[2][XC_NTASK], lat_sum[2], lat_n[2], lat_min[2], lat_max[2], assign, t_start, t_end[2]; } glob_t;
#define XG ((glob_t *)(XISA_SHARED_BASE + 0xE00u))
#define ME XS_SELF
#define SPAN ((XG->t_end[0] > XG->t_end[1] ? XG->t_end[0] : XG->t_end[1]) - XG->t_start)
_Static_assert(sizeof(xsched_t) <= 0x600, "scheduler state overlaps test state");

static void spawn(int k, uint32_t owner) { TASK_RESET(k); xc_spawn(&XCS->t[k], k, XC_ARENA(k), 0x1000, XC_BUF(k)); XCS->t[k].owner = owner; xisa_fence(); XCS->t[k].state = XC_READY_; }
static void alone(int k) { while (!xc_acquire(&XCS->t[k], ME)) { } uint32_t a = NOW(); xc_run(&XCS->t[k]); XG->tcyc[ME][k] = NOW() - a; xisa_fence(); XCS->t[k].state = XC_DONE_; }

/* Record the progress clock of task k on this core: time to reach 16 evenly
 * spaced safe points, and to the end; scaled so the end equals the plain run. */
static void curve(int k) {
    xc_ctx_t *t = &XCS->t[k]; volatile uint32_t *cum = XSS->cum[k][ME]; uint32_t N = XSS->total[k], sum = 0;
    while (!xc_acquire(t, ME)) { }
    cum[0] = 0;
    for (uint32_t j = 1; j <= 17; j++) {
        t->yield = 2; t->deadline = j <= 16 ? (N * j + 15u) / 16u : 0x7FFFFFFFu;
        if (t->leaf && t->points < t->deadline) { uint32_t a = NOW(); xc_run_until(t); sum += NOW() - a; }
        cum[j] = sum;
    }
#ifdef FW_ONEPASS                       /* coarse tasks: stopping 16 times costs nothing measurable */
    XG->tcyc[ME][k] = sum;
#endif
    for (uint32_t j = 1; j <= 17; j++) cum[j] = (uint32_t)(((uint64_t)cum[j] * XG->tcyc[ME][k] / sum) >> 4);
    xisa_fence(); t->state = XC_DONE_;
}

/* Ping-pong one task at every suspension; time from the decision to migrate on
 * one core to the repaired frame being ready to resume on the other. */
static void ping(int k) {
    xc_ctx_t *t = &XCS->t[k]; t->yield = 1;
    for (;;) {
        while (!xc_acquire(t, ME)) if (t->state == XC_DONE_) return;
        TASK_SCAN(k);
        uint32_t *f = (uint32_t *)t->leaf, lo = (uint32_t)(uintptr_t)__xc_text_start, hi = (uint32_t)(uintptr_t)__xc_text_end;
        if (f[0] - lo >= hi - lo) {
            xc_fixup(f, t);
            uint32_t d = NOW() - XG->stamp; XG->lat_sum[ME] += d; XG->lat_n[ME]++;
            if (d < XG->lat_min[ME]) XG->lat_min[ME] = d;
            if (d > XG->lat_max[ME]) XG->lat_max[ME] = d;
        }
        if (!xc_step(t)) { xisa_fence(); t->state = XC_DONE_; return; }
        XG->stamp = NOW(); xc_release(t, ME ^ 1u);
    }
}
static void run_random(uint32_t policy) {
    for (int left = 1; left;) { left = 0; for (int k = 0; k < XC_NTASK; k++) { if (xc_acquire(&XCS->t[k], ME)) xc_slice(&XCS->t[k], ME, policy); if (XCS->t[k].state != XC_DONE_) left = 1; } }
}
static void run_fifo(void) {                /* each core takes the next waiting task and keeps it */
    for (;;) { xs_lock(XSS, ME); uint32_t k = XSS->done_mask; if (k < XC_NTASK) XSS->done_mask = k + 1; xs_unlock(XSS, ME);
        if (k >= XC_NTASK) return; xc_run(&XCS->t[k]); xisa_fence(); XCS->t[k].state = XC_DONE_; }
}
static void run_static(void) { for (int k = 0; k < XC_NTASK; k++) if (((XG->assign >> k) & 1u) == ME) { while (!xc_acquire(&XCS->t[k], ME)) { } xc_run(&XCS->t[k]); xisa_fence(); XCS->t[k].state = XC_DONE_; } }

static void body(uint32_t ph) {
    if (ph == PH_ALONE && XG->assign == ME) alone((int)XG->k);
    else if (ph == PH_CURVE && XG->assign == ME) curve((int)XG->k);
    else if (ph == PH_FIFO) { run_fifo(); XG->t_end[ME] = NOW(); }
    else if (ph == PH_PING) ping((int)XG->k);
    else if (ph == PH_MIX || ph == PH_DEEP) run_random(ph == PH_MIX ? 2 : 3);
    else if (ph == PH_LAM) { xs_worker(); XG->t_end[ME] = NOW(); }
    else if (ph == PH_STATIC) { run_static(); XG->t_end[ME] = NOW(); }
}
#if defined(__arm__)
static void ps(const char *s) { while (*s) pc(*s++); }
static void pd(uint32_t v) { char b[11]; int i = 10; b[i] = 0; do { b[--i] = (char)('0' + v % 10); v /= 10; } while (v); ps(b + i); }
static void go(uint32_t ph) { XG->ack = 0; XG->t_start = NOW(); xisa_fence(); XG->phase = ph; body(ph); while (XG->ack != ph) { } XG->phase = PH_IDLE; while (XG->ack) { } }
static uint32_t npts[XC_NTASK];
static int check(const char *w) { int ok = 1; for (int k = 0; k < XC_NTASK; k++) if (!TASK_OK(k) || XCS->t[k].sp != XCS->t[k].base) { ok = 0; ps("  wrong: "); ps(xc_name(k)); ps("\n"); } ps(ok ? "  results match reference: " : "  RESULT MISMATCH: "); ps(w); ps("\n"); return ok; }
int main(void) {
    TASK_INIT();
    for (uint32_t *p = (uint32_t *)XISA_SHARED_BASE; p < (uint32_t *)(XISA_SHARED_BASE + 0x1000u); p++) *p = 0;
    xisa_fence(); XCS->magic = XISA_MAGIC; while (!XCS->rv_ready) { }
    int ok = 1; uint32_t mig = 0;
#ifdef FW_ONEPASS                       /* the Arm pass only counts safe points; times come from the clock recording */
#define ALONE_CORES 1u
#else
#define ALONE_CORES 2u
#endif
    for (uint32_t c = 0; c < ALONE_CORES; c++) { XG->assign = c; for (int k = 0; k < XC_NTASK; k++) { spawn(k, c); XG->k = (uint32_t)k; go(PH_ALONE); if (!c) npts[k] = XCS->t[k].points; } ok &= check(c ? "RISC-V alone" : "Arm alone"); }
    for (int k = 0; k < XC_NTASK; k++) XSS->total[k] = npts[k];
    for (uint32_t c = 0; c < 2; c++) { XG->assign = c; for (int k = 0; k < XC_NTASK; k++) { spawn(k, c); XG->k = (uint32_t)k; go(PH_CURVE); } }
    ok &= check("progress clock recording");
    for (int k = 0; k < XC_NTASK; k++) { ps("task "); ps(xc_name(k)); ps(" arm "); pd(XG->tcyc[0][k]); ps(" rv "); pd(XG->tcyc[1][k]); ps("\n"); }
#ifdef FW_CURVES
    for (uint32_t c = 0; c < 2; c++) for (int k = 0; k < XC_NTASK; k++) for (uint32_t j = 1; j < 18; j++) { ps("C "); pd(c); ps(" "); pd((uint32_t)k); ps(" "); pd(j); ps(" "); pd(XSS->cum[k][c][j] << 4); ps("\n"); }
#endif
#ifndef FW_SCHED_ONLY
    XG->lat_min[0] = XG->lat_min[1] = 0xFFFFFFFFu;
    for (int k = 0; k < XC_NTASK; k++) { spawn(k, 0); XG->k = (uint32_t)k; go(PH_PING); mig += XCS->t[k].migrations; }
    ok &= check("ping-pong at every suspension");
    TASK_SCAN_REPORT();
    for (uint32_t c = 0; c < 2; c++) { ps(c ? "latency arm->rv" : "latency rv->arm"); ps(" n "); pd(XG->lat_n[c]); ps(" avg "); pd(XG->lat_sum[c] / XG->lat_n[c]); ps(" min "); pd(XG->lat_min[c]); ps(" max "); pd(XG->lat_max[c]); ps("\n"); }
    for (int k = 0; k < XC_NTASK; k++) spawn(k, (uint32_t)k & 1u);
    go(PH_MIX); for (int k = 0; k < XC_NTASK; k++) mig += XCS->t[k].migrations;
    ok &= check("six tasks, random migration");
    for (int k = 0; k < XC_NTASK; k++) spawn(k, (uint32_t)k & 1u);
    go(PH_DEEP); for (int k = 0; k < XC_NTASK; k++) mig += XCS->t[k].migrations;
    ok &= check("six tasks, migration out of nested native calls");
#endif
    uint32_t best = 0xFFFFFFFFu, ba = 0;
    for (uint32_t m = 0; m < (1u << XC_NTASK); m++) { uint32_t s0 = 0, s1 = 0; for (int k = 0; k < XC_NTASK; k++) if ((m >> k) & 1u) s1 += XG->tcyc[1][k]; else s0 += XG->tcyc[0][k]; uint32_t w = s0 > s1 ? s0 : s1; if (w < best) { best = w; ba = m; } }
    for (int k = 0; k < XC_NTASK; k++) spawn(k, (ba >> k) & 1u);
    XG->assign = ba; go(PH_STATIC); ok &= check("best static placement");
    ps("makespan static "); pd(SPAN); ps(" mask "); pd(ba); ps("\n");
#ifdef FW_FIFO
    for (int k = 0; k < XC_NTASK; k++) spawn(k, 0);
    XSS->done_mask = 0; XSS->want[0] = XSS->want[1] = 0; go(PH_FIFO); ok &= check("first come, first served"); ps("makespan fifo "); pd(SPAN); ps("\n");
#endif
#ifndef FW_FIRST_POLICY                 /* 1: skip the policy that learns speeds online */
#define FW_FIRST_POLICY 0
#endif
    for (uint32_t prof = FW_FIRST_POLICY; prof < 2; prof++) {
        xsched_t *s = XSS; for (volatile uint32_t *p = (volatile uint32_t *)s; p < &s->profiled; p++) *p = 0;
        for (int k = 0; k < XC_NTASK; k++) { spawn(k, 0); s->rem[k] = npts[k]; s->last[k] = 2; s->at[k] = &XCS->t[k].points; }
        s->n = XC_NTASK; s->profiled = prof;
#ifdef XS_TRACE
        *(volatile uint32_t *)XS_TRACE = 0;
#endif
        go(PH_LAM); ok &= check(prof ? "LAM+ with progress clock" : "LAM+ learning online"); mig += s->migrations;
        ps(prof ? "makespan clock " : "makespan learn "); pd(SPAN); ps(" migrations "); pd(s->migrations); ps(" decisions "); pd(s->decisions); ps("\n");
#ifdef XS_TRACE
    { volatile uint32_t *T = (volatile uint32_t *)XS_TRACE; for (uint32_t e = 0; e < T[0]; e++) { ps("T "); pd(T[4*e+5] >> 8); ps(" "); pd(T[4*e+5] & 255u); ps(" "); pd(T[4*e+4] - XG->t_start); ps(" "); pd(T[4*e+6] - XG->t_start); ps(" "); pd(T[4*e+7]); ps("\n"); } }
#endif
    }
    ps(ok ? "ALL OK, migrations " : "FAILURE, migrations "); pd(mig); ps("\n");
    XG->phase = PH_STOP; plat_exit();
}
#else
int main(void) {
    TASK_INIT(); while (XCS->magic != XISA_MAGIC) { } xisa_fence(); XCS->rv_ready = 1;
    for (;;) { uint32_t p = XG->phase; if (p == PH_STOP) for (;;) { } if (!p || XG->ack == p) { if (!p) XG->ack = 0; for (volatile int d = 0; d < 20; d++) { } continue; } xisa_fence(); body(p); xisa_fence(); XG->ack = p; }
}
#endif

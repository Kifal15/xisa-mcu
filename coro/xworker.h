/* Per-core worker loop for the LAM+ scheduler (both images). */
#ifndef XWORKER_H
#define XWORKER_H
#include "xc_layout.h"
#include "xsched.h"
#define XSS ((xsched_t *)(XISA_SHARED_BASE + 0x800u))
#ifndef XS_QUANTUM
#define XS_QUANTUM 50000u            /* timer ticks */
#endif
#if defined(XC_PLATFORM)              /* header with xs_timer_init, xs_now, xs_alarm, XS_SELF and XS_TMASK, for example hw/payload/plat_rp2350.h */
#include XC_PLATFORM
#elif defined(XC_TIMER)               /* one free-running counter visible to both cores */
static inline void     xs_timer_init(void) { }
static inline uint32_t xs_now(void) { return *(volatile uint32_t *)XC_TIMER; }
/* One alarm per core: at time `when`, 1 is stored to *flag (0 cancels). In the
 * co-simulator this is a device; on the chip, a timer interrupt or a DMA
 * transfer paced by a timer does the same job. */
#define xs_alarm(flag, when) do { volatile uint32_t *A_ = (volatile uint32_t *)(XC_TIMER - 16u + 8u * XS_SELF); \
    A_[1] = 0; A_[0] = (when); A_[1] = (uint32_t)(uintptr_t)(flag); } while (0)
#define XS_TMASK 0xFFFFFFFFu
#if defined(__arm__)
#define XS_SELF 0u
#else
#define XS_SELF 1u
#endif
#elif defined(__arm__)
#define XS_TMASK 0xFFFFFFu
static inline void     xs_timer_init(void) { *(volatile uint32_t *)0xE000E014u = 0xFFFFFFu; *(volatile uint32_t *)0xE000E018u = 0; *(volatile uint32_t *)0xE000E010u = 5u; }
static inline uint32_t xs_now(void) { return 0xFFFFFFu - *(volatile uint32_t *)0xE000E018u; }          /* SysTick, 24-bit */
#define XS_SELF 0u
#else
#define XS_TMASK 0xFFFFFFu
static inline void     xs_timer_init(void) { }
static inline uint32_t xs_now(void) { return *(volatile uint32_t *)0x0200BFF8u & 0xFFFFFFu; }          /* CLINT mtime */
#define XS_SELF 1u
#endif
static void xs_worker(void) {
    xsched_t *s = XSS; const uint32_t me = XS_SELF, all = (1u << s->n) - 1u;
    int cur = -1; uint32_t t0 = 0, p0 = 0, budget = XS_QUANTUM;
    while (s->done_mask != all) {
        xs_lock(s, me);
        if (cur >= 0) {
            xc_ctx_t *t = &XCS->t[cur]; xs_account(s, (uint32_t)cur, me, (xs_now() - t0) & XS_TMASK, t->points - p0);
#ifdef XS_TRACE                       /* log each slice: start, core/task, end, safe points */
            { volatile uint32_t *T = (volatile uint32_t *)XS_TRACE; uint32_t e = T[0]; if (e < 500) { T[4*e+4] = t0; T[4*e+5] = me << 8 | (uint32_t)cur; T[4*e+6] = xs_now(); T[4*e+7] = t->points - p0; T[0] = e + 1; } }
#endif
            if (!t->leaf) s->done_mask |= 1u << cur;
            s->running[me] = 0;
        }
        cur = s->done_mask == all ? -1 : xs_pick(s, me, XS_QUANTUM, &budget);
        if (cur >= 0) {
            s->running[me] = (uint32_t)cur + 1u;
            if (s->last[cur] != me) { if (s->last[cur] < 2) { s->migrations++; XCS->t[cur].migrations++; } s->last[cur] = me; }
        }
        xs_unlock(s, me);
        if (cur < 0) { for (volatile int d = 0; d < 200; d++) { } continue; }
        xc_ctx_t *t = &XCS->t[cur]; p0 = t->points; t0 = xs_now();
#ifdef XC_TIMER
        t->yield = 0; xs_alarm(&t->yield, t0 + budget);        /* flag is raised asynchronously: no polling */
#else
        t->yield = 1;
#endif
#ifdef XC_TIMER
        xc_run_until(t); xs_alarm(0, 0);
#else
        while (xc_step(t) && ((xs_now() - t0) & XS_TMASK) < budget) { }
#endif
    }
}
#endif

/* LAM+ scheduler in firmware: learn per-ISA speed online, split the remaining
 * work optimally between one Arm and one RISC-V core, migrate at safe points.
 * Integer only (Hazard3 has no FPU); no cross-ISA atomics (Peterson's lock). */
#ifndef XSCHED_H
#define XSCHED_H
#include "../shared/xisa.h"
#define XS_MAX 8
typedef struct {
    volatile uint32_t n, done_mask, running[2];      /* running[c] = task + 1, 0 = none */
    volatile uint32_t want[2], turn;                  /* Peterson lock */
    volatile uint32_t rem[XS_MAX];                    /* remaining safe points */
    volatile uint32_t cpp[XS_MAX][2];                 /* learned cycles per safe point x16, 0 = unknown */
    volatile uint32_t last[XS_MAX];                   /* ISA that ran it last (2 = none) */
    volatile uint32_t cyc[XS_MAX][2], pts[XS_MAX][2]; /* totals behind cpp */
    volatile uint32_t migrations, decisions;
    /* Progress clock. Safe points are ISA-neutral, so "points passed" means the
     * same thing on both cores. cum[i][c][j] = cycles/16 core c needs to reach
     * safe point total[i]*j/16; entry 17 is the time to the end of the task. */
    volatile uint32_t profiled, total[XS_MAX], cum[XS_MAX][2][18];
    const volatile uint32_t *volatile at[XS_MAX];     /* live safe-point counter, 0 = use rem[] */
} xsched_t;

/* Cycles/16 that core c still needs for task i after p safe points. */
static uint32_t xs_left(const xsched_t *s, uint32_t i, uint32_t c, uint32_t p) {
    const volatile uint32_t *t = s->cum[i][c]; uint32_t N = s->total[i], j, f, done;
    if (p >= N) done = t[16];
#ifdef XS_EXACT_KNOTS                   /* entry j was recorded at the whole safe point ceil(N*j/16): matters for tasks with few of them */
    else { j = (p << 4) / N; uint32_t lo = (N * j + 15u) >> 4, hi = (N * (j + 1u) + 15u) >> 4; done = t[j] + (uint32_t)(((uint64_t)(t[j + 1] - t[j]) * (p - lo)) / (hi - lo)); (void)f; }
#else
    else { j = (p << 4) / N; f = (p << 4) - j * N; done = t[j] + (uint32_t)(((uint64_t)(t[j + 1] - t[j]) * f) / N); }
#endif
    return t[17] > done ? t[17] - done : 0;
}

static inline void xs_lock(xsched_t *s, uint32_t me) {
    s->want[me] = 1; xisa_fence(); s->turn = me ^ 1u; xisa_fence();
    while (s->want[me ^ 1u] && s->turn == (me ^ 1u)) { }
    xisa_fence();
}
static inline void xs_unlock(xsched_t *s, uint32_t me) { xisa_fence(); s->want[me] = 0; }

/* Optimal split of remaining work. a[i], r[i]: remaining time on Arm / RISC-V in
 * coarse units (each < 2^16). x[i] = Arm share, Q15. Returns the makespan. */
static uint32_t xs_split(uint32_t n, const uint32_t *a, const uint32_t *r, uint32_t *x) {
    uint32_t ord[XS_MAX], sa = 0, sr = 0;
    for (uint32_t i = 0; i < n; i++) {                /* insertion sort by r/a, largest first */
        uint32_t j = i; sa += a[i]; sr += r[i];
        while (j && r[ord[j - 1]] * a[i] < r[i] * a[ord[j - 1]]) { ord[j] = ord[j - 1]; j--; }
        ord[j] = i;
    }
    /* Fill the Arm core in this order until both cores finish together. That is
     * optimal unless the one task divided between them would then need both cores
     * at the same time; only in that case search, starting from this bound. */
    uint32_t la = 0, lr = sr, C0 = 0, clash = 0;
    for (uint32_t k = 0; k < n; k++) x[ord[k]] = 0;
    for (uint32_t k = 0; k < n; k++) {
        uint32_t i = ord[k];
        if (la + a[i] <= lr - r[i]) { x[i] = 32768u; la += a[i]; lr -= r[i]; continue; }
        x[i] = ((lr - la) << 15) / (a[i] + r[i]);
        uint32_t ta = (x[i] * a[i]) >> 15, tr = ((32768u - x[i]) * r[i]) >> 15;
        C0 = la + ta; clash = ta + tr > C0 + 1; break;
    }
    if (!C0) C0 = la;
    if (!clash) return C0;
    uint32_t lo = C0, hi = sa < sr ? sa : sr;
    for (uint32_t i = 0; i < n; i++) x[i] = sa <= sr ? 32768u : 0u;
    while (hi - lo > 1 + (hi >> 8)) {                 /* 0.4 % precision */
        uint32_t C = (lo + hi) >> 1, y[XS_MAX], m[XS_MAX]; int ok = 1; int32_t cap = (int32_t)C;
        for (uint32_t i = 0; i < n && ok; i++) {
            y[i] = 0; m[i] = 32768u;
            if (r[i] > C) { if (a[i] > C || a[i] >= r[i]) { ok = 0; break; } y[i] = ((r[i] - C) * 32768u) / (r[i] - a[i]); }
            if (a[i] > C) { m[i] = ((C - r[i]) * 32768u) / (a[i] - r[i]); }
            cap -= (int32_t)((y[i] * a[i]) >> 15);
        }
        if (ok && cap >= 0) {
            uint32_t load = 0;
            for (uint32_t k = 0; k < n; k++) {
                uint32_t i = ord[k], room = ((m[i] - y[i]) * a[i]) >> 15;
                if (room <= (uint32_t)cap) { y[i] = m[i]; cap -= (int32_t)room; }
                else { y[i] += ((uint32_t)cap << 15) / a[i]; cap = 0; }
                load += ((32768u - y[i]) * r[i]) >> 15;
            }
            ok = load <= C;
        } else ok = 0;
        if (ok) { hi = C; for (uint32_t i = 0; i < n; i++) x[i] = y[i]; } else lo = C;
    }
    return hi;
}

/* Record that core `me` spent dt cycles on task i and passed dp safe points. */
static inline void xs_account(xsched_t *s, uint32_t i, uint32_t me, uint32_t dt, uint32_t dp) {
    s->cyc[i][me] += dt; s->pts[i][me] += dp;
    if (s->pts[i][me]) { uint32_t c = (uint32_t)(((uint64_t)s->cyc[i][me] << 4) / s->pts[i][me]); s->cpp[i][me] = c ? c : 1u; }
    s->rem[i] = s->rem[i] > dp ? s->rem[i] - dp : 0;
}

/* Choose the task core `me` should run next; -1 = nothing useful now.
 * Call with the lock held. q = quantum in cycles; *budget receives how long the
 * task may run before the plan calls for another decision (at least q). */
static int xs_pick(xsched_t *s, uint32_t me, uint32_t q, uint32_t *budget) {
    *budget = q;
    uint32_t id[XS_MAX], a[XS_MAX], r[XS_MAX], x[XS_MAX], n = 0, other = me ^ 1u, big = 0;
    s->decisions++;
    for (uint32_t i = 0; i < s->n; i++) if (!((s->done_mask >> i) & 1u)) id[n++] = i;
    if (!n) return -1;
#define FREE(i) (s->running[other] != (i) + 1u)
    if (n > 1) for (uint32_t k = 0; k < n; k++) if (!s->profiled && FREE(id[k]) && !s->cpp[id[k]][me]) return (int)id[k];
    for (uint32_t k = 0; k < n; k++) {
        uint32_t i = id[k], ca = s->cpp[i][0], cr = s->cpp[i][1], rem = s->rem[i] ? s->rem[i] : 1u;
        if (s->at[i]) { uint32_t p = *s->at[i]; rem = s->total[i] > p ? s->total[i] - p : 1u; }
        if (!ca) ca = cr ? cr : 16u;
        if (!cr) cr = ca;
        if (s->profiled) { uint32_t p = s->total[i] - rem; a[k] = xs_left(s, i, 0, p) << 4; r[k] = xs_left(s, i, 1, p) << 4; }
        else { a[k] = (uint32_t)(((uint64_t)rem * ca) >> 4); r[k] = (uint32_t)(((uint64_t)rem * cr) >> 4); }
        if (a[k] > big) big = a[k];
        if (r[k] > big) big = r[k];
    }
    uint32_t sh = 0; while ((big >> sh) >= 32768u) sh++;                  /* scale to 15 bits */
    for (uint32_t k = 0; k < n; k++) { a[k] = (a[k] >> sh) + 1u; r[k] = (r[k] >> sh) + 1u; }
    uint32_t C = xs_split(n, a, r, x), slackq = (2u * q) >> sh, best = 0, bestkey = 0, allot = 0, sl[XS_MAX]; int pick = -1, whole = 0;
    for (uint32_t k = 0; k < n; k++) {
        sl[k] = 0xFFFFFFFFu;
        if (!FREE(id[k])) continue;
        uint32_t ta = (a[k] * x[k]) >> 15, tr = (r[k] * (32768u - x[k])) >> 15;
        if ((me == 0 ? ta : tr) < ((q / 2u) >> sh)) continue;             /* plan gives this core nothing of it */
        uint32_t used = ta + tr, slack = C > used ? C - used : 0; sl[k] = slack;
        uint32_t adv = me == 0 ? (r[k] << 12) / a[k] : (a[k] << 12) / r[k];
        /* Urgent tasks first, then by advantage. A task the plan divides between
         * the cores goes first on Arm and last on RISC-V, so that its two parts
         * cannot be wanted at the same time (Lawler-Labetoulle). */
        int split = (me == 0 ? tr : ta) >= ((q / 2u) >> sh);
        uint32_t key = slack <= slackq ? 0x80000000u + (0x7FFFFFFFu - slack) : split ? (me == 0 ? 0x7FFFFFFFu : 0u) : adv;
        if (pick < 0 || key > bestkey) { pick = (int)id[k]; bestkey = key; best = k; allot = me == 0 ? ta : tr; whole = !split; }
    }
    if (pick >= 0) {
        if (whole) allot += (allot >> 3) + 1u;                            /* let it finish: no stub left behind */
        for (uint32_t k = 0; k < n; k++) if (k != best && sl[k] < allot) allot = sl[k];
        uint32_t lim = ((s->profiled ? 40u : 10u) * q) >> sh; if (allot > lim) allot = lim;
        if ((allot << sh) > q) *budget = allot << sh;
        return pick;
    }
    if (n > 1) {
        /* Nothing planned here: help out only with a task this core can finish by
         * the planned end. The faster core of a task always passes this test, so
         * every task is eventually taken. */
        for (uint32_t k = 0; k < n; k++) if (FREE(id[k]) && (me == 0 ? a[k] : r[k]) <= C + 1u) return (int)id[k];
        return -1;
    }
    if (!FREE(id[0])) return -1;
    uint32_t cm = s->cpp[id[0]][me], co = s->cpp[id[0]][other];           /* last task: faster core only */
    if (s->profiled) { cm = me ? r[0] : a[0]; co = me ? a[0] : r[0]; }
    return (cm && (!co || cm <= co)) ? (int)id[0] : -1;
}
#undef FREE
#endif

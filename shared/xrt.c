/* XRT runtime + migration-safe benchmark tasks. Compiled for BOTH ISAs. */
#include "xrt.h"

/* ---------------- deterministic inputs ---------------------------------- */
static uint32_t lcg(uint32_t *s) { *s = *s * 1664525u + 1013904223u; return *s; }

void xrt_fill_inputs(void) {
    uint32_t s = 12345u;
    for (uint32_t i = 0; i < XRT_CRC_LEN; i++) XRT_CRC_BUF[i] = (uint8_t)(lcg(&s) >> 24);
    for (uint32_t i = 0; i < XRT_FIR_LEN; i++)
        XRT_FIR_IN[i] = (float)(int32_t)((lcg(&s) >> 16) & 0xFFFF) * (1.0f / 32768.0f) - 1.0f;
    for (uint32_t i = 0; i < XRT_MIX_LEN; i++) XRT_MIX_BUF[i] = lcg(&s);
}

/* ---------------- task definitions -------------------------------------- */
#define CRC_CHUNK 1024u
#define FIR_TAPS  16u
#define FIR_CHUNK 128u
#define MIX_CHUNK 512u                 /* words per step */
#define MIX_STEPS_PER_PHASE (XRT_MIX_LEN / MIX_CHUNK)
#define MIX_PHASES 8u

static const float fir_h[FIR_TAPS] = {
    -0.0101f, -0.0213f, 0.0119f, 0.0712f, 0.0425f, -0.1077f, -0.0964f, 0.6123f,
     0.6123f, -0.0964f, -0.1077f, 0.0425f, 0.0712f, 0.0119f, -0.0213f, -0.0101f };

static inline uint32_t f2u(float f) { union { float f; uint32_t u; } x; x.f = f; return x.u; }
static inline uint32_t rotl(uint32_t v, uint32_t r) { return (v << r) | (v >> (32u - r)); }

void xrt_task_init(xtask_t *t, uint32_t kind, uint32_t owner) {
    for (uint32_t i = 0; i < XRT_CTX_WORDS; i++) t->ctx[i] = 0;
    t->kind = kind; t->step = 0; t->result = 0; t->migrations = 0;
    t->steps_on[0] = t->steps_on[1] = 0;
    switch (kind) {
    case TK_CRC: t->nsteps = XRT_CRC_LEN / CRC_CHUNK; t->ctx[0] = 0xFFFFFFFFu; break;
    case TK_FIR: t->nsteps = XRT_FIR_LEN / FIR_CHUNK; break;
    case TK_MIX: t->nsteps = MIX_PHASES * MIX_STEPS_PER_PHASE; t->ctx[0] = 0xFFFFFFFFu; break;
    }
    t->owner = owner;
    xisa_fence();
    t->state = XT_READY;
}

/* One bounded unit of work. All state needed to continue is in t->ctx /
 * t->step and in shared buffers, so the next step may run on either ISA. */
int xrt_task_step(xtask_t *t) {
    uint32_t i = t->step;
    switch (t->kind) {
    case TK_CRC:
        t->ctx[0] = xisa_crc32_update(t->ctx[0], XRT_CRC_BUF + i * CRC_CHUNK, CRC_CHUNK);
        break;
    case TK_FIR: {
        uint32_t sum = t->ctx[0];
        for (uint32_t n = i * FIR_CHUNK; n < (i + 1) * FIR_CHUNK; n++) {
            float acc = 0.0f;
            for (uint32_t k = 0; k < FIR_TAPS; k++)
                if (n >= k) acc = acc + fir_h[k] * XRT_FIR_IN[n - k];
            XRT_FIR_OUT[n] = acc;
            sum = rotl(sum, 3) ^ f2u(acc);
        }
        t->ctx[0] = sum;
        break;
    }
    case TK_MIX: {
        uint32_t phase = i / MIX_STEPS_PER_PHASE, base = (i % MIX_STEPS_PER_PHASE) * MIX_CHUNK;
        uint32_t *w = XRT_MIX_BUF + base;
        if ((phase & 1u) == 0) {                 /* float phase */
            for (uint32_t j = 0; j < MIX_CHUNK; j++) {
                float x = (float)(w[j] & 0xFFFFu) * 0.75f + 1.5f;
                x = x * x / (x + 3.0f);
                w[j] = (w[j] & 0xFFFF0000u) ^ (uint32_t)x;
            }
        } else {                                 /* integer / bit-manip phase */
            uint32_t c = t->ctx[0];
            for (uint32_t j = 0; j < MIX_CHUNK; j++) {
                uint32_t v = rotl(w[j], 5) ^ (w[j] >> 3);
                v = (v & 0x55555555u) + ((v >> 1) & 0x55555555u);
                w[j] = v ^ (uint32_t)j;
                c = xisa_crc32_update(c, (const uint8_t *)&w[j], 4);
            }
            t->ctx[0] = c;
        }
        break;
    }
    }
    t->step = i + 1;
    if (t->step < t->nsteps) return 0;
    if (t->kind == TK_MIX) {                     /* fold final buffer into result */
        uint32_t c = t->ctx[0];
        for (uint32_t j = 0; j < XRT_MIX_LEN; j++) c = rotl(c, 7) ^ XRT_MIX_BUF[j];
        t->result = c;
    } else {
        t->result = (t->kind == TK_CRC) ? ~t->ctx[0] : t->ctx[0];
    }
    return 1;
}

/* Static affinity from the per-benchmark measurements: floating-point work
 * prefers the Cortex-M33 (FPU), integer/bit-manipulation work prefers
 * Hazard3. For TK_MIX the preference follows the phase of the NEXT step. */
uint32_t xrt_task_affinity(const xtask_t *t) {
    switch (t->kind) {
    case TK_FIR: return ISA_ARM;
    case TK_CRC: return ISA_RV;
    case TK_MIX: return ((t->step / MIX_STEPS_PER_PHASE) & 1u) ? ISA_RV : ISA_ARM;
    }
    return ISA_ARM;
}

/* ---------------- scheduler --------------------------------------------- */
#define SLICE_STEPS 4u

/* Ownership transfer at a safe point: publish context, then ownership. */
__attribute__((noinline)) void xrt_release(xtask_t *t, uint32_t target) {
    xisa_fence();
    t->migrations++;
    t->owner = target;
    xisa_fence();
    t->state = XT_READY;
}

/* Claim a task this core now owns (called after seeing READY && owner==self). */
__attribute__((noinline)) int xrt_acquire(xtask_t *t, uint32_t self) {
    if (t->state != XT_READY || t->owner != self) return 0;
    xisa_fence();                                /* see the published context */
    t->state = XT_RUNNING;
    return 1;
}

/* Policy decision at a safe point. */
__attribute__((noinline)) uint32_t xrt_decide(const xtask_t *t, uint32_t self) {
    uint32_t target = self;
    if (XRT->policy == POL_PINGPONG) {
        uint32_t k = XRT->pingpong_k ? XRT->pingpong_k : 1u;
        if (t->step % k == 0) target = self ^ 1u;
    } else if (XRT->policy == POL_AFFINITY) {
        target = xrt_task_affinity(t);
    }
    return target;
}

static void run_slice(xtask_t *t, uint32_t self) {
    for (uint32_t budget = SLICE_STEPS;;) {
        int done = xrt_task_step(t);
        t->steps_on[self]++;
        if (done) { xisa_fence(); t->state = XT_DONE; return; }
        /* ---- migration safe point ---- */
        XRT->safepoints[self]++;
        uint32_t target = xrt_decide(t, self);
        if (target != self) { xrt_release(t, target); return; }
        if (--budget == 0) { xisa_fence(); t->state = XT_READY; return; }
    }
}

void xrt_run_once(uint32_t self) {
    uint32_t n = XRT->ntasks;
    for (uint32_t i = 0; i < n; i++) {
        xtask_t *t = &XRT->task[i];
        if (xrt_acquire(t, self)) run_slice(t, self);
    }
}

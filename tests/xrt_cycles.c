/* Cycle cost of the XRT tasks and of the migration protocol, measured on a
 * single core with the architectural cycle counter.
 *   Hazard3: cycle-exact RTL (RP2350 configuration).
 *   Cortex-M33: picoem instruction-timing model (see results/README).
 * extra[] layout:
 *   0..2  total cycles to run CRC / FIR / MIX to completion (32 steps each)
 *   3     xrt_release()  cycles x100 (avg over N)
 *   4     xrt_acquire()  cycles x100
 *   5     xrt_decide()   cycles x100 (affinity policy)
 *   6     full migrate round trip, release+acquire, cycles x100
 *   7..9  result words CRC/FIR/MIX (must match the host reference)
 *   10    MIX: cycles spent in its floating-point phases (rest = integer)  */
#include "../shared/xrt.h"
#include "xb_result.h"

void initialise_board(void);
static inline uint32_t cyc(void) {
#if defined(__riscv)
    uint32_t v; __asm__ volatile("csrr %0, mcycle" : "=r"(v)); return v;
#else
    return *(volatile uint32_t *)0xE0001004u;
#endif
}
#define N 256u

int main(void) {
    initialise_board();
    xrt_shared_t *x = XRT;
    uint8_t *raw = (uint8_t *)x;
    for (uint32_t i = 0; i < sizeof(*x); i++) raw[i] = 0;
    xrt_fill_inputs();
    const uint32_t kinds[3] = { TK_CRC, TK_FIR, TK_MIX };
    for (uint32_t k = 0; k < 3; k++) {
        xtask_t *t = &x->task[k];
        xrt_task_init(t, kinds[k], ISA_ARM);
        uint32_t total = 0, fphase = 0;
        for (int done = 0; !done; ) {
            uint32_t ph = t->step / 4u;              /* MIX: 4 steps per phase */
            uint32_t t0 = cyc();
            done = xrt_task_step(t);
            uint32_t dt = cyc() - t0;
            total += dt;
            if (kinds[k] == TK_MIX && (ph & 1u) == 0) fphase += dt;
        }
        XB_RESULT->extra[k] = total;
        if (kinds[k] == TK_MIX) XB_RESULT->extra[10] = fphase;
        XB_RESULT->extra[7 + k] = t->result;
    }
    /* Migration protocol micro-benchmarks on a dedicated task record. */
    xtask_t *t = &x->task[3];
    xrt_task_init(t, TK_CRC, ISA_ARM);
    x->policy = POL_AFFINITY;
    uint32_t rel = 0, acq = 0, dec = 0, rt = 0, sink = 0;
    for (uint32_t i = 0; i < N; i++) {
        uint32_t self = i & 1u, other = self ^ 1u;
        t->owner = self; t->state = XT_RUNNING;
        uint32_t a = cyc(); xrt_release(t, other); uint32_t b = cyc();
        int ok = xrt_acquire(t, other);            uint32_t c = cyc();
        sink += (uint32_t)ok + xrt_decide(t, other); uint32_t d = cyc();
        rel += b - a; acq += c - b; dec += d - c; rt += c - a;
    }
    /* subtract the cost of an empty timed region */
    uint32_t e0 = cyc(), e1 = cyc(); uint32_t empty = e1 - e0;
    XB_RESULT->extra[3] = (rel * 100u) / N - empty * 100u;
    XB_RESULT->extra[4] = (acq * 100u) / N - empty * 100u;
    XB_RESULT->extra[5] = (dec * 100u) / N - empty * 100u;
    XB_RESULT->extra[6] = (rt * 100u) / N - empty * 100u;
    XB_RESULT->nextra = 11;
    XB_RESULT->cycles = sink;                       /* keep work alive */
    return 0;
}

/* XRT: cross-ISA cooperative runtime with live task migration.
 *
 * Model
 *   - Each task is a sequence of bounded steps. The boundary between two
 *     steps is a *migration safe point*.
 *   - All live task state is kept in an ISA-neutral context (xtask_t.ctx)
 *     that lives in shared SRAM. Data buffers are referenced by physical
 *     address, which is identical for both cores on RP2350, so migration
 *     moves NO data: only ownership of the task changes hands.
 *   - Ownership protocol (no cross-ISA atomics needed): only the current
 *     owner writes state/step/ctx. A task is runnable by core X iff
 *     state == XT_READY && owner == X. To migrate, the owner publishes the
 *     context (fence), writes owner := target (fence), then state := READY.
 */
#ifndef XRT_H
#define XRT_H
#include "xisa.h"

enum { XT_FREE = 0, XT_READY = 1, XT_RUNNING = 2, XT_DONE = 3 };
enum { POL_NONE = 0, POL_PINGPONG = 1, POL_AFFINITY = 2 };
enum { TK_CRC = 1, TK_FIR = 2, TK_MIX = 3 };

#define XRT_MAX_TASKS 4
#define XRT_CTX_WORDS 16

typedef struct {
    volatile uint32_t state;
    volatile uint32_t owner;          /* ISA allowed to run it */
    volatile uint32_t migrations;
    uint32_t kind;
    uint32_t step, nsteps;
    uint32_t steps_on[2];             /* steps executed per ISA */
    uint32_t result;
    uint32_t ctx[XRT_CTX_WORDS];      /* ISA-neutral live state */
} xtask_t;

typedef struct {
    volatile uint32_t magic;
    volatile uint32_t rv_ready;
    volatile uint32_t stop;
    volatile uint32_t policy;
    volatile uint32_t pingpong_k;     /* migrate every k steps (POL_PINGPONG) */
    volatile uint32_t epoch;
    xisa_ring_t to_rv, to_arm;        /* milestone-1 message rings */
    xtask_t task[XRT_MAX_TASKS];
    volatile uint32_t ntasks;
    volatile uint32_t safepoints[2];  /* safe-point checks per ISA */
    uint8_t  data[2048];              /* milestone-1 zero-copy payload */
} xrt_shared_t;

#define XRT ((xrt_shared_t *)XISA_SHARED_BASE)

/* Large shared data area for tasks, after the control block. */
#define XRT_BUF_BASE   (XISA_SHARED_BASE + 0x4000u)
#define XRT_CRC_BUF    ((uint8_t *)(XRT_BUF_BASE))            /* 32 KB */
#define XRT_CRC_LEN    (32u * 1024u)
#define XRT_FIR_IN     ((float *)(XRT_BUF_BASE + 0x8000u))    /* 4096 floats */
#define XRT_FIR_OUT    ((float *)(XRT_BUF_BASE + 0xC000u))
#define XRT_FIR_LEN    4096u
#define XRT_MIX_BUF    ((uint32_t *)(XRT_BUF_BASE + 0x10000u)) /* 2048 words */
#define XRT_MIX_LEN    2048u

/* Implemented once in shared/xrt.c, compiled into both images. */
void     xrt_task_init(xtask_t *t, uint32_t kind, uint32_t owner);
int      xrt_task_step(xtask_t *t);          /* returns 1 when finished */
uint32_t xrt_task_affinity(const xtask_t *t);/* preferred ISA for next step */
void     xrt_fill_inputs(void);
void     xrt_run_once(uint32_t self);        /* one scheduler pass */
void     xrt_release(xtask_t *t, uint32_t target);
int      xrt_acquire(xtask_t *t, uint32_t self);
uint32_t xrt_decide(const xtask_t *t, uint32_t self);
#endif

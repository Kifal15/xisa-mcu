/* Redundant execution (xdmr.h): shared-memory layout. Also used by the
 * simulator (cosim/inject.hpp), so only 32-bit integers appear here.
 *
 *   0x20040000  block of core 0: mailbox, replica 0, .bss and stack    32 KB
 *   0x20048000  block of core 1                                        32 KB
 *   0x20050000  checkpoint slot 0      0x20054000  checkpoint slot 1
 *   0x20058000  configuration and the `solo` flag
 * Each core may write only to its own block, and to the inactive checkpoint slot
 * while it saves (MPU on the Cortex-M33, PMP on Hazard3).
 *
 * A replica is  0x0000 task context   0x0058 frame arena   0x1080 task buffer.
 * Every pointer into a replica differs by exactly XD_D from its twin and every
 * other word is equal. XD_D must not be a power of two: then no single-bit error
 * can turn a pointer into its twin or make a word look like a pointer. */
#ifndef XDMR_LAYOUT_H
#define XDMR_LAYOUT_H
#include <stdint.h>
#ifndef XISA_SHARED_BASE
#define XISA_SHARED_BASE 0x20040000u
#endif
#define XD_S         0x2800u                   /* size of a replica */
#define XD_D         0x8800u                   /* distance between the replicas */
#define XD_ARENA_OFF 0x58u
#define XD_ARENA_SZ  0x1000u
#define XD_BUF_OFF   0x1080u
#define XD_BUF_SZ    (XD_S - XD_BUF_OFF)
#define XD_BLK       128u                      /* unit of work and of the pointer bitmap: 32 words */
#define XD_C_ADDR(k) (XISA_SHARED_BASE + 0x8000u * (uint32_t)(k))
#define XD_C_SZ      0x8000u
#define XD_R_ADDR(k) (XISA_SHARED_BASE + 0x1000u + XD_D * (uint32_t)(k))
#define XD_K_ADDR(k) (XISA_SHARED_BASE + 0x10000u + 0x4000u * (uint32_t)(k))
#define XD_K_SZ      0x4000u
#define XD_G_ADDR    (XISA_SHARED_BASE + 0x18000u)
#define XD_G_SZ      0x1000u
#define XD_MAGIC     0x444D5231u
#define XD_FIN_OK    0x600D600Du               /* finished redundantly; the result is the final checkpoint */
#define XD_FIN_SOLO  0x501050A0u               /* result released by the only surviving core */
#define XD_FIN_STOP  0x57095709u               /* stopped safely: no result */
enum { XD_M_DMR = 0, XD_M_ALONE = 1 };         /* mode: redundant, or unprotected on core `alone` */
enum { XD_F_HALF = 1, XD_F_NOSAVE = 2 };     /* flags: each core compares only one half (enough for random faults); do not save (measurement only) */

typedef struct {                               /* mailbox of a core, written by that core only */
    volatile uint32_t sp;                      /* first: the runtime's stack pointer while the task runs */
    volatile uint32_t lease;                   /* the time until which this core must not be given up */
    volatile uint32_t nbad, nback;             /* failed rounds since the last commit; attempts to roll back */
    volatile uint32_t seq, val[2];             /* barrier number and the values given to the last two barriers */
    volatile uint32_t crash;                   /* set by the trap handler: 1 + cause */
    volatile uint32_t out, fin;                /* result and XD_FIN_* */
    volatile uint32_t t_start, t_end, t_run, t_wait, t_cmp;    /* cycles */
    volatile uint32_t t_detect, t_resume;      /* first error found; first re-execution started */
    volatile uint32_t ncmp, words, retries, fallbacks, bad, max_wait, max_run, resyncs, reason;
    volatile uint32_t aud[3];                  /* XD_AUDIT: pointers, code pointers in frame headers, elsewhere */
    volatile uint32_t object;                  /* "I was given up although I kept my lease": a result of the other core alone does not count */
} xd_core_t;
typedef struct {
    volatile uint32_t magic, mode, kind, interval, retry_max, run_max[2], wait_sync, flags, alone, protect;   /* configuration; protect: ~0, or 0 to measure without write protection */
    struct { volatile uint32_t tab, nfn, lo, hi, trap; } img[2];    /* set at boot by each core: its function table, text range, trap handler */
    /* length of a lease: run_max[k] while core k runs the task up to the next rendezvous, wait_sync in the runtime */
    volatile uint32_t solo;                    /* 1 + the core that continues alone */
    volatile uint32_t want[2], turn;           /* Peterson lock around `solo` */
    volatile uint32_t nlog, log[3 * 32];       /* XD_AUDIT: offset, word 0, word 1 */
} xd_t;
/* One per half, written by the core that saved it. sum: checksum of this half; other: of the other half,
 * if this core has checked that too (else 0); end: the task has finished. */
typedef struct { uint32_t epoch, used, buflen, end, sum, chk, other, pad; } xd_hdr_t;
typedef struct { xd_hdr_t h[2]; uint32_t map[XD_S / XD_BLK], data[XD_S / 4]; } xd_slot_t;
#endif

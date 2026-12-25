/* Shared-SRAM layout and C view of the runtime (used by both images). */
#ifndef XC_LAYOUT_H
#define XC_LAYOUT_H
#include "../shared/xisa.h"
#ifndef XC_NTASK
#define XC_NTASK 6
#endif
typedef struct { volatile uint32_t state, owner, yield; void *leaf; uint8_t *sp, *base, *limit;
  uint32_t points, migrations, fixups, depth, max_depth, max_bytes, result, rng, kind; volatile uint32_t deadline;
  void *caller, *native, *arg; uint32_t ret[2] __attribute__((aligned(8))); } xc_ctx_t;
#ifndef __cplusplus
_Static_assert(__builtin_offsetof(xc_ctx_t, ret) == 80 && sizeof(xc_ctx_t) == 88, "keep struct Ctx in xcoro.hpp in step");
#endif
typedef struct { volatile uint32_t magic, rv_ready, stop, policy, ntask; xc_ctx_t t[XC_NTASK]; } xc_shared_t;
#define XCS        ((xc_shared_t *)XISA_SHARED_BASE)
#define XC_ARENA(k) ((uint8_t *)(XISA_SHARED_BASE + 0x1000u + 0x1000u * (uint32_t)(k)))
#define XC_BUF(k)   ((uint8_t *)(XISA_SHARED_BASE + 0x8000u + 0x4000u * (uint32_t)(k)))
enum { XC_READY_ = 1, XC_DONE_ = 3 };
#ifdef __cplusplus
extern "C" {
#endif
void xc_spawn(xc_ctx_t *, int kind, uint8_t *arena, uint32_t size, uint8_t *buf);
void xc_run(xc_ctx_t *); int xc_step(xc_ctx_t *); int xc_run_until(xc_ctx_t *);
void xc_slice(xc_ctx_t *, uint32_t self, uint32_t policy);
void xc_sample(xc_ctx_t *);
void xc_release(xc_ctx_t *, uint32_t target); int xc_acquire(xc_ctx_t *, uint32_t self);
const char *xc_name(int kind);
uint32_t xc_plain_run(xc_ctx_t *, int kind, uint8_t *buf);
#ifdef __cplusplus
}
#endif
#endif

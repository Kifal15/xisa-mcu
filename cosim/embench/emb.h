/* Firmware side of the Embench tasks (mixed pair: fw.c, identical pairs: pair.c). */
#ifndef EMB_H
#define EMB_H
#include <string.h>
#include "emb_sel.h"
#ifdef XC_PLAIN
#define EMB_BODY(p) emb_##p##_body
#else
#define EMB_BODY(p) 0
#endif
#define X(k, p, n) void emb_##p##_init(void); int emb_##p##_verify(int); int emb_##p##_body(int); \
    extern uint32_t __xr##k[], __xd##k[], __xd##k##_end[], __xb##k[], __xb##k##_end[];
EMB_LIST(X)
#undef X
extern char __xs_start[], __xs_load[];
typedef struct { const char *name; int reps; void (*init)(void); int (*verify)(int), (*body)(int); uint32_t *ro, *data, *dend, *bss, *bend; } emb_t;
static const emb_t emb[] = {
#define X(k, p, n) { #p, n, emb_##p##_init, emb_##p##_verify, EMB_BODY(p), __xr##k, __xd##k, __xd##k##_end, __xb##k, __xb##k##_end },
EMB_LIST(X)
#undef X
};
/* Fresh data before every run, as after a reset, so that a check never sees results of an earlier run. */
static void emb_reset(int k) {
    const emb_t *e = &emb[k];
    memcpy(e->ro, __xs_load + ((char *)e->ro - __xs_start), (size_t)((char *)e->dend - (char *)e->ro));
    memset(e->bss, 0, (size_t)((char *)e->bend - (char *)e->bss)); e->init();
}
static inline void emb_core_init(void) {
#if defined(__riscv)
    extern char __tls_base[]; __asm__ volatile("mv tp, %0" :: "r"(__tls_base));      /* errno of the C library */
#endif
}
/* Words that look like addresses in the code of either image. */
static int emb_code_word(uint32_t w) { return (w - 0x20000000u < 0x1E000u) || (w - 0x20060000u < 0x1E000u); }
static uint32_t emb_scan_at[2];                          /* addresses of the last two such words */
static uint32_t emb_scan(const uint32_t *p, const uint32_t *e, uint32_t *sum) {
    uint32_t n = 0, s = *sum;
    for (; p < e; p++) { uint32_t w = *p; if (emb_code_word(w)) { emb_scan_at[n++ & 1u] = (uint32_t)(uintptr_t)p; w = 0xC0DEu; } s = ((s << 5) | (s >> 27)) ^ w; s *= 0x9E3779B1u; }
    *sum = s; return n;
}
/* Checksum over all variables of program k. Every run of the same work must leave the same value. */
static uint32_t emb_state(int k, uint32_t *ptrs) { uint32_t s = 1; *ptrs = emb_scan(emb[k].data, emb[k].dend, &s); *ptrs += emb_scan(emb[k].bss, emb[k].bend, &s); return s; }
#endif

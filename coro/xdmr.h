/* xdmr: one task as two replicas on two cores, which may have different ISAs.
 *
 * Rendezvous  Safe points are numbered identically on both ISAs, so "stop at safe
 *             point n" (yield = 2, deadline = n) brings both replicas to the same
 *             program point. There the machine stacks and registers hold nothing of
 *             the task: context, used arena and buffer are its complete state.
 * Compare     Word by word. Two words agree if they are
 *               equal;                                       (data)
 *               or offsets into their own replica are equal; (pointer)
 *               or both are the entry point of the same coroutine function in the
 *               image of their core.                         (code pointer)
 *             As the replicas are at different addresses, the comparison also tells
 *             pointers from data without any type information.
 * Save        The same pass writes a position- and ISA-neutral copy: pointers as
 *             offsets, code pointers as function indices, both marked in a bitmap.
 *             It goes to the inactive one of two slots; each core writes one half. The
 *             copy is taken from replica 0 and its checksum from replica 1.
 * Commit      Both cores compare everything and compute the checksums of both halves. A
 *             core signs with these two checksums; a slot is a checkpoint only if both
 *             cores have signed the same. So nothing is used later that only one core
 *             has checked: its checker may be wrong too. (XD_F_HALF: each core checks
 *             one half, except at the end. That is faster, and enough if a fault is
 *             random and hits one core once.) The final checkpoint is the result.
 * Recovery    On a mismatch both cores restore their replica from the last
 *             checkpoint and run on. After retry_max failures in a row they stop.
 * Isolation   Each core can write only to its own memory (MPU / PMP), so the errors of
 *             one core cannot reach the other replica or the last checkpoint. What a core
 *             needs from memory that the other one can write (configuration, function
 *             tables) it copies once, checks, and never reads again: otherwise a faulty
 *             core could crash a healthy one with a bad address and finish alone.
 * Failover    A core is given up when it takes a trap or its lease runs out. The other
 *             one restores the last checkpoint and finishes alone. Only a core itself
 *             can extend its lease, and it does so while it waits: a faulty core that
 *             arrives early, or at the wrong barrier, cannot give up a healthy one. If
 *             one core stops because the two disagree, the other one stops too.
 * Release     A core whose own checks are broken may still declare a healthy one dead.
 *             A core that is given up although it kept its lease objects in its mailbox.
 *             Whoever uses the result accepts that of a single core only if this core
 *             holds `solo` and the other one took a trap or let its lease run out, and
 *             has neither objected nor stopped. (In the simulator: Inj::done.) */
#ifndef XDMR_H
#define XDMR_H
#include "xc_layout.h"
#include "xdmr_layout.h"
#ifndef XD_ME
#error "define XD_ME as 0 or 1 (on the chip: from CPUID / mhartid)"
#endif
#define XD_G      ((xd_t *)XD_G_ADDR)
#define XD_C(k)   ((xd_core_t *)XD_C_ADDR(k))
#define XD_SELF   XD_C(XD_ME)
#define XD_PEER   XD_C(1 - XD_ME)
#define XD_CTX    ((xc_ctx_t *)XD_R_ADDR(XD_ME))
#define XD_MAXBACK (16u * (xd_cfg.retry_max + 1u))
#define XD_HASH(h, w) ((((h) << 1) | ((h) >> 31)) ^ (w))
_Static_assert(sizeof(xc_ctx_t) <= XD_ARENA_OFF && (XD_D & (XD_D - 1)), "replica layout");
_Static_assert(sizeof(xd_slot_t) <= XD_K_SZ && sizeof(xd_t) <= XD_G_SZ && sizeof(xd_core_t) <= 0x1000, "shared layout");
#ifndef XD_NOW
#define XD_NOW() (*(volatile uint32_t *)XC_TIMER)          /* a counter both cores can read */
#endif
#define XD_STR2(x) #x
#define XD_STR(x) XD_STR2(x)
#if XD_ME == 0                                             /* XD_SELF->sp, as a number for the assembler */
#define XD_SPSAVE 0x20040000
#else
#define XD_SPSAVE 0x20048000
#endif
_Static_assert(XD_SPSAVE == XD_C_ADDR(XD_ME) && __builtin_offsetof(xd_core_t, sp) == 0, "stack pointer save");
uint32_t xc_buf_len(int kind);
extern const uint32_t xc_fn_table[]; extern const char __xc_text_start[], __xc_text_end[];

/* This core's own copy of what it needs from shared memory. */
static struct { uint32_t mode, kind, interval, retry_max, run_max[2], wait_sync, flags, alone, known, lo, hi, tab[2][XD_NFN]; } xd_cfg;
static void xd_config(void) {
    const xd_t *g = XD_G;
    xd_cfg.mode = g->mode; xd_cfg.kind = g->kind; xd_cfg.interval = g->interval; xd_cfg.retry_max = g->retry_max; xd_cfg.wait_sync = g->wait_sync; xd_cfg.flags = g->flags; xd_cfg.alone = g->alone;
    for (int k = 0; k < 2; k++) xd_cfg.run_max[k] = g->run_max[k];
}
/* The function tables of both images, at the first rendezvous, when both cores have announced theirs.
 * The other core may announce nonsense: no address outside the SRAM is used. Returns 0 then. */
#define XD_IN_SRAM(a, n) ((a) - 0x20000000u <= 0x80000u - (n) && !((a) & 3u))
static __attribute__((noinline)) int xd_learn(void) {
    for (int k = 0; k < 2; k++) {
        uint32_t tab = k == XD_ME ? (uint32_t)xc_fn_table : XD_G->img[k].tab;
        if (!XD_IN_SRAM(tab, 4u * XD_NFN)) return 0;
        for (uint32_t i = 0; i < XD_NFN; i++) xd_cfg.tab[k][i] = ((const uint32_t *)tab)[i];
    }
    xd_cfg.lo = XD_ME ? XD_G->img[0].lo : (uint32_t)__xc_text_start; xd_cfg.hi = XD_ME ? XD_G->img[0].hi : (uint32_t)__xc_text_end;
    if (!XD_IN_SRAM(xd_cfg.lo & ~3u, 4u) || !XD_IN_SRAM(xd_cfg.hi & ~3u, 4u) || xd_cfg.lo > xd_cfg.hi) return 0;
    return xd_cfg.known = 1;
}

/* Values given to barriers: phase in the top byte, any two at least two bits apart. */
enum { XD_ARRIVE = 0x10000000, XD_GOOD = 0x25000000, XD_BAD = 0x3A000000, XD_BACK = 0x4C000000, XD_DONE = 0x53000000, XD_PH = 0x7F000000 };

/* ---- Write protection: a faulty core must not reach what the other one needs. ----
 * To be switched on by the first instructions after reset: a core whose startup code goes
 * wrong (say, a loop that clears memory and does not end) is as dangerous as any other.
 * No branches on the way: a core that gets branches wrong must not skip it.
 * Without it a wild store can damage the other replica, the module constants, the
 * other core's code or the last checkpoint. Reads are not restricted. */
#if defined(__arm__)
#define XD_MPU(r) (*(volatile uint32_t *)(0xE000ED00u + (r)))
static void xd_ro(uint32_t n, uint32_t base, uint32_t end) { XD_MPU(0x98) = n; XD_MPU(0x9C) = base | 4u; XD_MPU(0xA0) = base < end ? (end - 32u) | 1u : 0; }       /* privileged read-only */
static void xd_protect(void) {
    uint32_t own = XD_C_ADDR(XD_ME);
    xd_ro(0, XD_K_ADDR(0), XD_K_ADDR(0) + XD_K_SZ); xd_ro(1, XD_K_ADDR(1), XD_K_ADDR(1) + XD_K_SZ); xd_ro(2, XD_G_ADDR, XD_G_ADDR + XD_G_SZ);     /* regions 0-2 can be opened */
    xd_ro(3, 0, own); xd_ro(4, own + XD_C_SZ, XD_K_ADDR(0)); xd_ro(5, XD_G_ADDR + XD_G_SZ, 0xE0000000u);
    XD_MPU(0x94) = 5u & XD_G->protect; __asm__ volatile("dsb\n isb");          /* on; everything else: default map */
}
static void xd_open(uint32_t n, int on) {                       /* n: 0, 1 checkpoint slot, 2 configuration */
    XD_MPU(0x98) = n; uint32_t l = XD_MPU(0xA0); XD_MPU(0xA0) = on ? l & ~1u : l | 1u; __asm__ volatile("dsb\n isb");
}
#else
#define XD_NAPOT(base, size) (((base) >> 2) | (((size) >> 3) - 1u))
static void xd_protect(void) {
    __asm__ volatile("csrw pmpaddr1, %0\n csrw pmpaddr2, %1\n csrw pmpcfg0, %2\n csrw 0xbd0, %3"        /* PMPCFGM0: apply to machine mode too */
        :: "r"(XD_NAPOT(XD_C_ADDR(XD_ME), XD_C_SZ)), "r"(0xFFFFFFFFu), "r"(0x001D1B00u), "r"(7u & XD_G->protect));        /* 1: own block RW, 2: everything RX, 0: window, off */
}
static void xd_open(uint32_t n, int on) {
    uint32_t a = n == 2 ? XD_NAPOT(XD_G_ADDR, XD_G_SZ) : XD_NAPOT(XD_K_ADDR(n), XD_K_SZ);
    __asm__ volatile("csrc pmpcfg0, %0" :: "r"(0x1B)); if (on) __asm__ volatile("csrw pmpaddr0, %0\n csrs pmpcfg0, %1" :: "r"(a), "r"(0x1B)); __asm__ volatile("" ::: "memory");
}
#endif

#ifdef XD_AUDIT                                 /* is this word the resume pointer of a live frame? */
static int xd_is_header(uint32_t off) {
    for (uint32_t *f = (uint32_t *)XD_CTX->leaf; f; f = (uint32_t *)f[3]) if (off == (uint32_t)f - XD_R_ADDR(XD_ME)) return 1;      /* f[0] resume, f[3] caller */
    return 0;
}
#endif
/* Two unequal words that are not pointers into the replicas: the only legal case is
 * the same coroutine entry point in both images. */
static __attribute__((noinline)) int xd_code(uint32_t off, uint32_t *x, uint32_t *y) {
    uint32_t a = *x, b = *y;
    uint32_t w = (a & ~3u) - 4u;                                /* the index is stored in front of every entry point */
    if (w - xd_cfg.lo < xd_cfg.hi - xd_cfg.lo) {      /* `a` may be any damaged word: only read inside the image */
        uint32_t i = *(const uint32_t *)w;
        if (i < XD_NFN && xd_cfg.tab[0][i] == a && xd_cfg.tab[1][i] == b) {
#ifdef XD_AUDIT
            XD_SELF->aud[xd_is_header(off) ? 1 : 2]++;
#endif
            *x = *y = i | 0x80000000u; return 1; }
    }
#ifdef XD_AUDIT                                 /* count and record what is left instead of failing */
    xd_t *g = XD_G; uint32_t n = g->nlog; if (n < 32) { g->log[3 * n] = off; g->log[3 * n + 1] = a; g->log[3 * n + 2] = b; } g->nlog = n + 1; return 1;
#endif
    if (!XD_SELF->bad) XD_SELF->bad = off | 0x80000000u;
    return 0;
}

/* Word-by-word comparison of n words that contain pointers. Returns 0 on a real difference. */
static __attribute__((noinline)) int xd_slow(const uint32_t *a, uint32_t n, uint32_t *o, uint32_t *sum, uint32_t *bits, uint32_t bit) {
    uint32_t h = *sum, m = 0;
    for (const uint32_t *b = a + XD_D / 4, *e = a + n; a < e; bit <<= 1) {
        uint32_t x = *a++, y = *b++;
        if (x != y) {
            uint32_t ox = x - XD_R_ADDR(0), oy = y - XD_R_ADDR(1); m |= bit;
            if (ox == oy && ox <= XD_S) {                                   /* pointer: keep the offset */
                x = ox; y = oy;
#ifdef XD_AUDIT
                XD_SELF->aud[0]++;
#endif
            }
            else if (!xd_code((uint32_t)(a - 1) - XD_R_ADDR(0), &x, &y)) return 0;
        }
        *o++ = x; h = XD_HASH(h, y);
    }
    *sum = h; *bits |= m; return 1;
}
/* Compare bytes [off, end) of both replicas; sum: also compute the checksum of their
 * neutral form; save: also write that form to the slot. Eight words at a time; a group
 * with any difference is done again by xd_slow. The copy comes from replica 0, the
 * checksum from replica 1. The check at the end is for damaged addresses: they would
 * read the same wrong place in both replicas. */
static inline __attribute__((always_inline)) int xd_range(uint32_t off, uint32_t end, xd_slot_t *s, uint32_t *psum, const int sum, const int save) {
    const uint32_t *a = (const uint32_t *)(XD_R_ADDR(0) + off), *e = (const uint32_t *)(XD_R_ADDR(0) + end); uint32_t *o = &s->data[off / 4], *m = &s->map[off / XD_BLK];
    uint32_t h = *psum, scratch[8];
    while (a < e) {
        const uint32_t *be = (uint32_t)((const char *)e - (const char *)a) > XD_BLK ? a + XD_BLK / 4 : e; uint32_t bits = 0, bit = 1;
        for (; be - a >= 8; a += 8, bit <<= 8) {
            uint32_t d = 0, g = h, x, y;
#define W(i) x = a[i]; y = a[(i) + XD_D / 4]; d |= x ^ y; if (save) o[i] = x; if (sum) g = XD_HASH(g, y);
            W(0) W(1) W(2) W(3) W(4) W(5) W(6) W(7)
#undef W
            if (__builtin_expect(d != 0, 0)) { if (!xd_slow(a, 8, save ? o : scratch, &h, &bits, bit)) return 0; } else h = g;
            if (save) o += 8;
        }
        if (a < be) { if (!xd_slow(a, (uint32_t)(be - a), save ? o : scratch, &h, &bits, bit)) return 0; o += be - a; a = be; }
        if (save) *m++ = bits;
        if (sum) h = XD_HASH(h, bits);
    }
    if ((uint32_t)a != XD_R_ADDR(0) + end || (save && (uint32_t)o != (uint32_t)s->data + end)) return 0;
    *psum = h; return 1;
}
/* The state is n1 blocks of context + used arena and n2 blocks of buffer; `half`
 * selects the first or second half of them, 2 all. f(off, end) for each piece. */
#define XD_PIECES(used, buflen, half, f) do { \
    uint32_t n1_ = ((used) + XD_BLK - 1u) / XD_BLK, n2_ = ((buflen) + XD_BLK - 1u) / XD_BLK, n_ = n1_ + n2_; \
    uint32_t lo_ = (half) == 1 ? n_ / 2 : 0, hi_ = (half) == 0 ? n_ / 2 : n_; \
    if (lo_ < n1_) { uint32_t e_ = hi_ * XD_BLK; f(lo_ * XD_BLK, e_ < (used) ? e_ : (used)); } \
    if (hi_ > n1_) { uint32_t b_ = lo_ > n1_ ? lo_ - n1_ : 0, e_ = (hi_ - n1_) * XD_BLK; f(XD_BUF_OFF + b_ * XD_BLK, XD_BUF_OFF + (e_ < (buflen) ? e_ : (buflen))); } } while (0)

/* A header is written only after its half was found equal, so a slot whose two headers
 * are intact and agree is a complete checkpoint: slots describe themselves. A core
 * that sees the round fail withdraws its signature. */
static uint32_t xd_hdr_chk(const xd_hdr_t *h) { return ~(h->epoch * 3u + h->used * 5u + h->buflen * 7u + h->sum + h->other * 9u + (h->end << 30)); }

/* Compare everything, or one half unless `full`; save this core's half. Returns 0 on a
 * mismatch, else a number that both cores must arrive at. With `full` it covers the
 * checksums of both halves: a core that reads the wrong place in both replicas (a
 * damaged base address) finds them equal, but not the checksum of the other core. */
static __attribute__((noinline)) uint32_t xd_compare(uint32_t epoch, uint32_t buflen, uint32_t slot, uint32_t end, int full, int save) {
    slot &= 1u; xd_slot_t *s = (xd_slot_t *)XD_K_ADDR(slot);
    if (!xd_cfg.known && !xd_learn()) return 0;
    uint32_t used = (uint32_t)XD_CTX->sp - XD_R_ADDR(XD_ME), sum = epoch, sum2 = epoch;
    if (used < XD_ARENA_OFF || used > XD_ARENA_OFF + XD_ARENA_SZ || (used & 7u)) return 0;
    if (save) {
        xd_open(slot, 1);
#define F(o, e) if (!xd_range(o, e, s, &sum, 1, 1)) { xd_open(slot, 0); return 0; }
        XD_PIECES(used, buflen, XD_ME, F);
#undef F
        xisa_fence(); xd_open(slot, 0);
    } else {
#define F(o, e) if (!(full ? xd_range(o, e, s, &sum, 1, 0) : xd_range(o, e, s, &sum, 0, 0))) return 0
        XD_PIECES(used, buflen, XD_ME, F);
#undef F
    }
    if (full) {
#define F(o, e) if (!xd_range(o, e, s, &sum2, 1, 0)) return 0
        XD_PIECES(used, buflen, 1 - XD_ME, F);
#undef F
    }
    if (save) {
        xd_open(slot, 1); xd_hdr_t *h = &s->h[XD_ME];
        h->epoch = epoch; h->used = used; h->buflen = buflen; h->end = end; h->sum = sum; h->other = full ? sum2 : 0; h->chk = xd_hdr_chk(h);
        xisa_fence(); xd_open(slot, 0);
    }
    if (full) {
        sum = XD_ME ? sum2 * 31u + sum : sum * 31u + sum2;
    } else sum = 0;
    XD_SELF->words += used / 4u + buflen / 4u;
    return XD_GOOD | ((epoch * 0x10001u + used * 31u + buflen * 7u + end + (sum ^ sum >> 13)) & 0xFFFFFFu);
}

/* The round failed: withdraw this core's signature from the slot it may have signed. */
static void xd_void(uint32_t slot) { xd_open(slot, 1); xd_hdr_t *h = &((xd_slot_t *)XD_K_ADDR(slot))->h[XD_ME]; h->epoch = 0; h->chk = 0; xisa_fence(); xd_open(slot, 0); }

/* The newest checkpoint not newer than `lim`; 0 if there is none (start again). */
static uint32_t xd_pick(uint32_t lim, uint32_t buflen, uint32_t *slot) {
    uint32_t best = 0;
    for (uint32_t k = 0; k < 2; k++) {
        const xd_hdr_t *h = ((xd_slot_t *)XD_K_ADDR(k))->h; uint32_t e = h[0].epoch, used = h[0].used;
        if (e > best && e <= lim && h[1].epoch == e && h[1].used == used && h[0].end == h[1].end && h[0].buflen == buflen && h[1].buflen == buflen && h[0].chk == xd_hdr_chk(&h[0]) && h[1].chk == xd_hdr_chk(&h[1])
            && (!(h[0].other | h[1].other) || (h[0].other == h[1].sum && h[1].other == h[0].sum))
            && used >= XD_ARENA_OFF && used <= XD_ARENA_OFF + XD_ARENA_SZ) { best = e; *slot = k; }
    }
    return best;
}
/* Load the checkpoint in `slot` into this core's replica: rebase pointers and give code
 * pointers this core's addresses. Returns 0 if its data do not match its checksums. */
static __attribute__((noinline)) int xd_restore(uint32_t slot, uint32_t buflen) {
    const xd_slot_t *s = (const xd_slot_t *)XD_K_ADDR(slot); uint32_t epoch = s->h[0].epoch, used = s->h[0].used, base = XD_R_ADDR(XD_ME);
    for (uint32_t half = 0; half < 2; half++) {
        uint32_t sum = epoch;
#define F(o, end) for (uint32_t p = (o), e = (end); p < e; ) { \
            uint32_t bits = s->map[p / XD_BLK], all = bits, be = e - p > XD_BLK ? p + XD_BLK : e; \
            for (; p < be; p += 4, bits >>= 1) { uint32_t v = s->data[p / 4]; sum = XD_HASH(sum, v); \
                if (bits & 1u) v = v >> 31 ? xc_fn_table[v & 0xFFFFu] : v + base; \
                *(uint32_t *)(base + p) = v; } \
            sum = XD_HASH(sum, all); }
        XD_PIECES(used, buflen, half, F);
#undef F
        if (sum != s->h[half].sum) return 0;
    }
    return 1;
}

static __attribute__((noreturn)) void xd_halt(void) { for (;;) { } }
static __attribute__((noreturn)) void xd_stop(uint32_t why) { XD_SELF->reason = why; XD_SELF->t_end = XD_NOW(); xisa_fence(); XD_SELF->fin = XD_FIN_STOP; xd_halt(); }

/* This core was given up. If it has kept its lease it objects (see the top of this file). */
static __attribute__((noreturn, noinline)) void xd_given_up(void) {
    if ((int32_t)(XD_NOW() - XD_SELF->lease) <= 0) XD_SELF->object = 1;
    xisa_fence(); xd_halt();
}
/* Become the only core. The first one to ask wins; the other one is halted. */
static void xd_claim(uint32_t why) {
    xd_t *g = XD_G; xd_open(2, 1); g->want[XD_ME] = 1; g->turn = 1 - XD_ME; xisa_fence();
    for (uint32_t t0 = XD_NOW(); g->want[1 - XD_ME] && g->turn == 1 - XD_ME && XD_NOW() - t0 < xd_cfg.wait_sync; ) { }     /* a faulty core may never let go */
    if (!g->solo) g->solo = 1 + XD_ME;
    xisa_fence(); g->want[XD_ME] = 0; xisa_fence(); xd_open(2, 0);
    if (g->solo != 1 + XD_ME) xd_given_up();
    XD_SELF->reason = why;
}

/* The next barrier: give `val`, get the other core's value. 0: the other core is lost.
 * Barriers are numbered; the number a core has reached is in its mailbox, nowhere else. */
static __attribute__((noinline)) int xd_sync(uint32_t val, uint32_t *other) {
    xd_core_t *me = XD_SELF, *ot = XD_PEER; uint32_t n = me->seq + 1u, d, now, t0 = XD_NOW(), late = 0;
    me->val[n & 1u] = val; xisa_fence(); me->seq = n; xisa_fence();
    while ((d = ot->seq - n) > 1u) {            /* there, or already at the next barrier */
        const uint32_t lease = xd_cfg.wait_sync;
        if (ot->fin == XD_FIN_STOP) xd_stop(8);                /* it saw a disagreement: nobody knows who is wrong */
        if (ot->crash) { xd_claim(2); return 0; }
        if (XD_G->solo) xd_given_up();          /* the other core gave up on this one */
        now = XD_NOW(); me->lease = now + lease;
        if ((int32_t)(now - (ot->lease ? ot->lease : t0 + lease)) > 0) { xd_claim(3); return 0; }
        if (now - t0 > xd_cfg.run_max[1 - XD_ME] + 4u * lease) {        /* it is alive, but waits at another barrier: the later number counts */
            n = me->seq; d = ot->seq - n; t0 = now;
            if ((int32_t)d > 1) { n = ot->seq; me->val[n & 1u] = XD_BAD; xisa_fence(); me->seq = n; me->resyncs++; }
            else if (++late > 4u) xd_stop(9);
        }
    }
    xisa_fence(); *other = ot->val[n & 1u]; me->lease = XD_NOW() + xd_cfg.wait_sync;
    return 1;
}

/* Run the task to its next stop. The runtime trusts no register that the task code
 * could have damaged: callee-saved registers come back from the stack, the stack
 * pointer from the mailbox. */
void xd_guarded(xc_ctx_t *t);
#if defined(__arm__)
__asm__(".pushsection .text\n.syntax unified\n.thumb\n.align 2\n.thumb_func\nxd_guarded:\n push {r3-r11, lr}\n ldr r1, =" XD_STR(XD_SPSAVE) "\n str sp, [r1]\n bl xc_run_until\n"
        " ldr r1, =" XD_STR(XD_SPSAVE) "\n ldr sp, [r1]\n pop {r3-r11, pc}\n.ltorg\n.popsection");
#else
__asm__(".pushsection .text\n.align 2\nxd_guarded:\n addi sp, sp, -64\n sw ra, 0(sp)\n sw s0, 4(sp)\n sw s1, 8(sp)\n sw s2, 12(sp)\n sw s3, 16(sp)\n sw s4, 20(sp)\n sw s5, 24(sp)\n sw s6, 28(sp)\n sw s7, 32(sp)\n"
        " sw s8, 36(sp)\n sw s9, 40(sp)\n sw s10, 44(sp)\n sw s11, 48(sp)\n li t0, " XD_STR(XD_SPSAVE) "\n sw sp, 0(t0)\n call xc_run_until\n li t0, " XD_STR(XD_SPSAVE) "\n lw sp, 0(t0)\n"
        " lw ra, 0(sp)\n lw s0, 4(sp)\n lw s1, 8(sp)\n lw s2, 12(sp)\n lw s3, 16(sp)\n lw s4, 20(sp)\n lw s5, 24(sp)\n lw s6, 28(sp)\n lw s7, 32(sp)\n lw s8, 36(sp)\n lw s9, 40(sp)\n lw s10, 44(sp)\n lw s11, 48(sp)\n"
        " addi sp, sp, 64\n ret\n.popsection");
#endif

static void xd_spawn(int kind, uint32_t buflen) {
    uint32_t r = XD_R_ADDR(XD_ME);
    for (uint32_t p = 0; p < XD_ARENA_OFF; p += 4) *(uint32_t *)(r + p) = 0;
    for (uint32_t p = 0; p < buflen; p += 4) *(uint32_t *)(r + XD_BUF_OFF + p) = 0;
    xc_spawn(XD_CTX, kind, (uint8_t *)(r + XD_ARENA_OFF), XD_ARENA_SZ, (uint8_t *)(r + XD_BUF_OFF));
}
static void xd_note_error(void) { if (!XD_SELF->t_detect) XD_SELF->t_detect = XD_NOW(); }
static void xd_note_resume(void) { if (!XD_SELF->t_resume) XD_SELF->t_resume = XD_NOW(); }

/* The other core is lost: finish alone from the last intact checkpoint. */
static void xd_alone(uint32_t epoch) {
    xd_core_t *me = XD_SELF; xc_ctx_t *t = XD_CTX; int kind = (int)xd_cfg.kind; uint32_t buflen = xc_buf_len(kind), slot = 0, e = epoch;    /* none that the lost core has signed since */
    xd_note_error(); me->lease = XD_NOW() + 0x7FFFFFFFu;
    while ((e = xd_pick(e, buflen, &slot)) && !xd_restore(slot, buflen)) { me->fallbacks++; e--; }
    if (!e) xd_spawn(kind, buflen);
    xd_note_resume(); t->yield = 0; xd_guarded(t);
    me->out = t->result; me->t_end = XD_NOW(); xisa_fence(); me->fin = XD_FIN_SOLO;
}

/* Bring both replicas back to the newest checkpoint both cores accept.
 * Returns its epoch (0: started again), or -1 if the other core is lost. */
static int xd_rollback(uint32_t *slot) {
    xd_core_t *me = XD_SELF; uint32_t lim = 0xFFFFFFu, o, e;
    for (;;) {
        int kind = (int)xd_cfg.kind; uint32_t buflen = xc_buf_len(kind);
        if (++me->nback > XD_MAXBACK) xd_stop(5);
        e = xd_pick(lim, buflen, slot);
        if (!xd_sync(XD_BACK | e, &o)) return -1;
        if ((o & XD_PH) != XD_BACK) continue;                               /* the other core is one or two barriers behind on its way here */
        if ((o &= 0xFFFFFFu) != e) { lim = o < e ? o : e; continue; }
        int r = 1; if (e) r = xd_restore(*slot, buflen); else { xd_spawn(kind, buflen); *slot = 1; }
        if (!xd_sync(XD_DONE | (uint32_t)r, &o)) return -1;
        if (r && o == (XD_DONE | 1u)) return (int)e;
        if ((o & XD_PH) != XD_DONE) continue;
        me->fallbacks++; lim = e ? e - 1 : 0;                          /* damaged checkpoint: use the one before */
    }
}

static void xd_run(void) {
    xd_core_t *me = XD_SELF; xc_ctx_t *t = XD_CTX;
    uint32_t epoch = 0, slot = 1, o, a, b;     /* epoch: last committed checkpoint, in `slot` */
    me->t_start = XD_NOW(); me->lease = me->t_start + xd_cfg.wait_sync;
    for (uint32_t k = 0; k < 2; k++) { xd_open(k, 1); ((xd_slot_t *)XD_K_ADDR(k))->h[XD_ME].epoch = 0; xisa_fence(); xd_open(k, 0); }
    xd_spawn((int)xd_cfg.kind, xc_buf_len((int)xd_cfg.kind));
    for (;;) {
        a = XD_NOW();
        if (epoch) { t->yield = 2; t->deadline = t->points + xd_cfg.interval; me->lease = a + xd_cfg.run_max[XD_ME]; xd_guarded(t); b = XD_NOW(); me->t_run += b - a; if (b - a > me->max_run) me->max_run = b - a;
            me->lease = b + xd_cfg.wait_sync; a = b; }
        t->state = 0; t->owner = 0; t->migrations = 0; t->fixups = 0; t->native = 0;       /* bookkeeping of this core, not task state */
        const uint32_t end = t->leaf == 0, pt = XD_ARRIVE | end << 24 | (t->points & 0xFFFFFFu), flags = xd_cfg.flags;
        if (!xd_sync(pt, &o)) break;
        b = XD_NOW(); me->t_wait += b - a; if (b - a > me->max_wait) me->max_wait = b - a;
        a = b;
        const int full = end || !(flags & XD_F_HALF), save = !(flags & XD_F_NOSAVE);     /* before a result is released both cores always check everything */
        const uint32_t ok = o == pt ? xd_compare(epoch + 1, xc_buf_len((int)xd_cfg.kind), slot ^ 1u, end, full, save) : 0;
        if (!xd_sync(ok ? ok : XD_BAD, &o)) break;
        b = XD_NOW(); me->t_cmp += b - a; me->ncmp++;
        if (ok && o == ok) {                                                /* commit */
            if (end) { me->out = t->result; me->t_end = XD_NOW(); xisa_fence(); me->fin = XD_FIN_OK; return; }
            epoch++; slot ^= 1u; me->nbad = 0; continue;
        }
        xd_note_error(); xd_void(slot ^ 1u); me->retries++;
        if (++me->nbad > xd_cfg.retry_max) xd_stop(1);
        int e = xd_rollback(&slot); if (e < 0) break;
        epoch = (uint32_t)e; xd_note_resume();
    }
    xd_alone(epoch);
}
#endif

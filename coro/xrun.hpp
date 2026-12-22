// Runtime half of the task module (part of the shared IR).
extern "C" {
extern const uint32_t xc_fn_table[];        // index -> code address, emitted by retarget.py
extern const char __xc_text_start[], __xc_text_end[];   // this image's code range (linker)

struct FrameHdr { uint32_t resume, destroy; };           // LLVM switched-resume frame header

static inline void fence() { __atomic_thread_fence(__ATOMIC_SEQ_CST); }

// Rewrite code pointers written by the other ISA. The word before each
// resume/destroy entry point holds its module-wide index (LLVM prefix data).
__attribute__((noinline)) void xc_fixup(FrameHdr *f, Ctx *c) {
    uint32_t i = *(const uint32_t *)((f->resume  & ~1u) - 4u);
    uint32_t j = *(const uint32_t *)((f->destroy & ~1u) - 4u);
    f->resume = xc_fn_table[i]; f->destroy = xc_fn_table[j];
    c->fixups++;
}

// Resume the innermost frame once. Returns after a call, a return or an
// XPOINT suspension; every such return is a legal migration point.
static inline void step(Ctx *c) {
    FrameHdr *f = (FrameHdr *)c->leaf;
    uint32_t lo = (uint32_t)(uintptr_t)__xc_text_start, hi = (uint32_t)(uintptr_t)__xc_text_end;
    if (__builtin_expect(f->resume - lo >= hi - lo, 0)) xc_fixup(f, c);
    __builtin_coro_resume(f);
}

void xc_spawn(Ctx *c, int kind, uint8_t *arena, uint32_t size, uint8_t *buf) {
    c->sp = c->base = arena; c->limit = arena + size;
    c->yield = 0; c->points = c->migrations = c->fixups = c->depth = c->max_depth = c->max_bytes = c->result = 0;
    c->kind = (uint32_t)kind; c->rng = 0x9E3779B9u ^ (uint32_t)kind;
    auto t = root(*c, kind, buf);
    t.h.promise().out = (void *)&c->yield;  // the root's int result (0) needs a slot
    c->leaf = t.h.address();
}

// Run to completion on this core.
void xc_run(Ctx *c) { while (c->leaf) step(c); }
// Run until the yield flag asks for a stop: 1 at the next trampoline return,
// 2 once `points` reaches `deadline`. Returns 0 when the task has finished.
int  xc_run_until(Ctx *c) {
    while (c->leaf) { step(c); uint32_t y = c->yield; if (y == 1 || (y == 2 && (int32_t)(c->points - c->deadline) >= 0)) break; }
    return c->leaf != nullptr;
}
// Run until the next return to the trampoline.
int  xc_step(Ctx *c) { step(c); return c->leaf != nullptr; }

__attribute__((noinline)) void xc_release(Ctx *c, uint32_t target) {
    fence(); c->migrations++; c->owner = target; fence(); c->state = XC_READY;
}
__attribute__((noinline)) int xc_acquire(Ctx *c, uint32_t self) {
    if (c->state != XC_READY || c->owner != self) return 0;
    fence(); c->state = XC_RUNNING; return 1;
}

// Test policies: 0 never migrate; 1 migrate at EVERY trampoline return (all
// calls, returns and safe points); 2 migrate pseudo-randomly, about 1 in 8.
void xc_slice(Ctx *c, uint32_t self, uint32_t policy) {
    c->yield = policy != 0;
    for (;;) {
        step(c);
        if (!c->leaf) { fence(); c->state = XC_DONE; return; }
        if (policy == 1) { xc_release(c, self ^ 1u); return; }
        if (policy == 2) {
            uint32_t r = c->rng; r ^= r << 13; r ^= r >> 17; r ^= r << 5; c->rng = r;
            if ((r & 7u) == 0) { xc_release(c, self ^ 1u); return; }
        }
    }
}
}  // extern "C"

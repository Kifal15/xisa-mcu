// Runtime half of the task module (part of the shared IR).
extern "C" {
extern const uint32_t xc_fn_table[];        // index -> code address, emitted by retarget.py
extern const char __xc_text_start[], __xc_text_end[];   // this image's code range (linker)

struct FrameHdr { uint32_t resume, unused; };             // LLVM switched-resume frame header; retarget.py drops the destroy pointer

static inline void fence() { __atomic_thread_fence(__ATOMIC_SEQ_CST); }

// Rewrite a code pointer written by the other ISA. The word before each resume
// entry point holds its module-wide index (LLVM prefix data).
__attribute__((noinline)) void xc_fixup(FrameHdr *f, Ctx *c) {
    uint32_t i = *(const uint32_t *)((f->resume  & ~1u) - 4u);
    f->resume = xc_fn_table[i];
    c->fixups++;
}

// The yield flag is set: 1 stops everywhere, 2 once `points` reaches `deadline`.
static inline bool must_stop(Ctx *c) {
    uint32_t y = c->yield;
    return y == 1 || (y == 2 && (int32_t)(c->points - c->deadline) >= 0);
}
__attribute__((noinline)) void xc_yield(Ctx *c, void *frame) {
    if (must_stop(c)) { c->leaf = frame; xc_leave(&c->native); }
}

// Trampoline: resume the innermost frame; when it finishes, go on with its caller.
// Runs inside xc_enter. A frame that suspends leaves through xc_leave with its own
// address in `leaf`, so a normal return of the resume function means it has finished.
struct Frame { FrameHdr h; Ctx *ctx; void *cont; };       // header and promise
static_assert(offsetof(Ctx, ret) == 80 && sizeof(Ctx) == 88, "keep xc_layout.h in step");
static inline void resume_leaf(Ctx *c) {
    Frame *f = (Frame *)c->leaf;
    uint32_t lo = (uint32_t)(uintptr_t)__xc_text_start, hi = (uint32_t)(uintptr_t)__xc_text_end;
    if (__builtin_expect(f->h.resume - lo >= hi - lo, 0)) xc_fixup(&f->h, c);
    void *cont = f->cont;
    __builtin_coro_resume(f);
    c->leaf = cont;
}
static void body_run(Ctx *c)  { do resume_leaf(c); while (c->leaf && !must_stop(c)); }
static void body_step(Ctx *c) { resume_leaf(c); }
static void body_root(Ctx *c) { root(*c, (int)c->kind, (uint8_t *)c->arg); }

void xc_enter(Ctx *c, void (*body)(Ctx *), void **save);  // xswitch.S

void xc_spawn(Ctx *c, int kind, uint8_t *arena, uint32_t size, uint8_t *buf) {
    c->sp = c->base = arena; c->limit = arena + size;
    c->points = c->migrations = c->fixups = c->depth = c->max_depth = c->max_bytes = c->result = 0;
    c->kind = (uint32_t)kind; c->rng = 0x9E3779B9u ^ (uint32_t)kind;
    c->caller = nullptr; c->arg = buf;
    c->yield = 1; xc_enter(c, body_root, &c->native); c->yield = 0;   // stops before its first statement
}

// Run until the yield flag asks for a stop. Returns 0 when the task has finished.
int  xc_run_until(Ctx *c) { xc_enter(c, body_run, &c->native); return c->leaf != nullptr; }
// Run to completion on this core.
void xc_run(Ctx *c) { while (c->leaf) xc_enter(c, body_run, &c->native); }
// Run until the next suspension or until the innermost suspended frame finishes. With
// yield == 1 that is the next call, return or safe point.
int  xc_step(Ctx *c) { xc_enter(c, body_step, &c->native); return c->leaf != nullptr; }

// Test harness: depth of the call chain and arena use of a suspended task.
void xc_sample(Ctx *c) {
    uint32_t d = 0, used = (uint32_t)(c->sp - c->base);
    for (Frame *f = (Frame *)c->leaf; f; f = (Frame *)f->cont) d++;
    c->depth = d;
    if (d > c->max_depth) c->max_depth = d;
    if (used > c->max_bytes) c->max_bytes = used;
}

__attribute__((noinline)) void xc_release(Ctx *c, uint32_t target) {
    fence(); c->migrations++; c->owner = target; fence(); c->state = XC_READY;
}
__attribute__((noinline)) int xc_acquire(Ctx *c, uint32_t self) {
    if (c->state != XC_READY || c->owner != self) return 0;
    fence(); c->state = XC_RUNNING; return 1;
}

// Test policies: 0 never migrate; 1 migrate at EVERY trampoline return (all calls,
// returns and safe points); 2 the same suspensions, migrate pseudo-randomly, about 1
// in 8; 3 run without interruption for 1 to 32 safe points, then migrate: the task is
// then usually several native calls deep.
static uint32_t rnd(Ctx *c) { uint32_t r = c->rng; r ^= r << 13; r ^= r >> 17; r ^= r << 5; return c->rng = r; }
void xc_slice(Ctx *c, uint32_t self, uint32_t policy) {
    if (policy == 0) c->yield = 0;
    else if (policy == 3) { c->deadline = c->points + 1 + (rnd(c) & 31u); c->yield = 2; }
    else c->yield = 1;
    for (;;) {
        if (policy) xc_sample(c);
        if (policy == 1 || policy == 2) xc_step(c); else xc_run_until(c);
        if (!c->leaf) { fence(); c->state = XC_DONE; return; }
        if (policy == 1 || policy == 3 || (rnd(c) & 7u) == 0) { xc_release(c, self ^ 1u); return; }
    }
}
}  // extern "C"

// xcoro: live cross-ISA migration of suspended C++20 coroutines.
//
// Idea
//   LLVM lowers a coroutine (CoroSplit) in the target-independent middle end:
//   the frame layout is fixed in IR as constant offsets, before any backend
//   runs. We compile the task module to IR ONCE and hand that same IR to both
//   the Arm and the RISC-V backend. Both ISAs are little-endian ILP32 with
//   identical scalar alignment, so every frame has the same layout on both by
//   construction: no stack transformation, no metadata, no modified backend.
//
//   The only ISA-specific word a suspended frame needs is the resume pointer in its
//   header. Every resume function carries its module-wide index as LLVM prefix data
//   (one word before the entry point), and each image has an index -> address table
//   in the same order. A frame that was last run on the other ISA is recognised by
//   its code address and fixed up lazily, just before it is resumed. Migrating a task
//   is therefore O(1) in call depth: only ownership moves; frames deeper in the chain
//   are fixed when (and if) they are returned to.
//
// Calls
//   A coroutine call first suspends the caller, which puts everything it still needs
//   into its frame, and then runs the child as an ordinary nested call. If the child
//   finishes, control simply returns: no trampoline, no indirect jump, no code-pointer
//   check. If a suspension is requested at any depth, the innermost frame is recorded
//   and the whole native stack is dropped at once (xswitch.S), because the frames
//   already hold all state. Afterwards the trampoline in xrun.hpp resumes the chain
//   frame by frame, on either ISA. The fast path is thus like the fast clone of
//   Cilk-5, and suspending does not unwind the callers.
//
// Rules for task code
//   - first parameter is `Ctx &c`; call other tasks with XCALL(f(c, ...));
//   - code between two suspension points may keep nothing on the native stack that
//     must survive one: no alloca'd buffers or references held outside the frame
//     (ordinary locals are safe, the compiler puts them into the frame);
//   - XPOINT(ctx) is a migration safe point;
//   - no pointers to functions or vtables in state that lives across XPOINT /
//     XCALL (checked for module data by xcheck.py; code pointers other than
//     the frame header are not translated).
#ifndef XCORO_HPP
#define XCORO_HPP
#include <stdint.h>
#include <stddef.h>

enum { XC_FREE = 0, XC_READY = 1, XC_RUNNING = 2, XC_DONE = 3 };

struct Ctx {                       // one per task, lives in shared SRAM
    volatile uint32_t state;
    volatile uint32_t owner;       // ISA that may run it: 0 Arm, 1 RISC-V
    volatile uint32_t yield;       // 0 run on, 1 suspend at every XPOINT, 2 once points reaches deadline
    void    *leaf;                 // innermost suspended frame, 0 when done
    uint8_t *sp, *base, *limit;    // LIFO frame arena
    uint32_t points;               // safe points passed
    uint32_t migrations;
    uint32_t fixups;               // frames whose code pointers were fixed
    uint32_t depth, max_depth;     // live frames
    uint32_t max_bytes;            // arena high-water mark
    uint32_t result;
    uint32_t rng;                  // used by the random migration policy
    uint32_t kind;
    volatile uint32_t deadline;    // yield == 2: safe-point count at which to suspend
    void    *caller;               // coroutine call in progress: frame of the caller
    void    *native;               // native stack pointer of the trampoline (this core only)
    void    *arg;                  // argument of the root coroutine
    alignas(8) uint32_t ret[2];    // result of the last coroutine that finished
};

#ifdef XC_PLAIN
// ---- Baseline build: the same task source as ordinary functions. ----------
template <class T> using Task = T;
#define XCALL(call)  (call)
#define XPOINT(ctx)  ((void)0)
#define XRET         return
#else
// ---- Minimal freestanding <coroutine>. -------------------------------------
namespace std {
template <class R, class...> struct coroutine_traits { using promise_type = typename R::promise_type; };
template <class P = void> struct coroutine_handle;
template <> struct coroutine_handle<void> {
    void *p = nullptr;
    static coroutine_handle from_address(void *a) { coroutine_handle h; h.p = a; return h; }
    void *address() const { return p; }
    void resume() const { __builtin_coro_resume(p); }
    void destroy() const { __builtin_coro_destroy(p); }
};
template <class P> struct coroutine_handle {
    void *p = nullptr;
    static coroutine_handle from_address(void *a) { coroutine_handle h; h.p = a; return h; }
    static coroutine_handle from_promise(P &pr) {
        coroutine_handle h; h.p = __builtin_coro_promise((char *)&pr, alignof(P), true); return h; }
    P &promise() const { return *(P *)__builtin_coro_promise(p, alignof(P), false); }
    void *address() const { return p; }
    void destroy() const { __builtin_coro_destroy(p); }
    operator coroutine_handle<void>() const { return coroutine_handle<void>::from_address(p); }
};
struct suspend_never {
    __attribute__((always_inline)) bool await_ready() const noexcept { return true; }
    __attribute__((always_inline)) void await_suspend(coroutine_handle<>) const noexcept {}
    __attribute__((always_inline)) void await_resume() const noexcept {}
};
}  // namespace std

extern "C" void xc_leave(void **save);        // xswitch.S: drop the native stack, return from xc_enter
extern "C" bool xc_never();                   // always false; retarget.py folds it after CoroSplit
extern "C" void xc_yield(Ctx *c, void *frame);  // yield is set: suspend here if the task must stop
#define XC_INLINE __attribute__((always_inline))

// Suspend `frame` if the yield flag asks for it. A suspension does not return through
// the callers: their state is complete in their own frames, so the native stack is dropped.
struct Yield {
    Ctx &c;
    XC_INLINE bool await_ready() const noexcept { return __builtin_expect(c.yield == 0, 1); }
    template <class P> XC_INLINE bool await_suspend(std::coroutine_handle<P> h) const noexcept {
        xc_yield(&c, h.address()); return xc_never(); }
    XC_INLINE void await_resume() const noexcept {}
};
struct SafePoint : Yield {
    XC_INLINE bool await_ready() const noexcept { c.points++; return Yield::await_ready(); }
};

template <class T> struct Task {
    static_assert(sizeof(T) <= sizeof(Ctx::ret) && __is_trivially_copyable(T), "results travel in Ctx::ret");
    using value_type = T;
    struct promise_type {
        Ctx  *ctx;
        void *cont;                           // caller's frame, read by the trampoline only
        template <class... A> XC_INLINE promise_type(Ctx &c, A &&...) : ctx(&c), cont(c.caller) {}
        // LIFO arena: coroutine frames of one task nest like stack frames.
        template <class... A> XC_INLINE static void *operator new(size_t n, Ctx &c, A &&...) {
            uint8_t *b = c.sp; c.sp = b + ((n + 7u) & ~7u);
#ifndef XC_NO_CHECK                          // arena overflow: 3 to 5 cycles per call
            if (__builtin_expect(c.sp > c.limit, 0)) __builtin_trap();
#endif
#if defined(XC_DMR) && !defined(XC_DMR_NOZERO)   // redundant execution compares whole frames: leave no stale words in them
            for (uint32_t *w = (uint32_t *)b; w < (uint32_t *)c.sp; w++) *w = 0;
#endif
            return b;
        }
        XC_INLINE static void operator delete(void *, size_t) {}          // see final_suspend
        XC_INLINE Task get_return_object() { return {}; }
        XC_INLINE Yield initial_suspend() const noexcept { return { *ctx }; }   // every call is a migration point
        XC_INLINE std::suspend_never final_suspend() noexcept {
            ctx->sp = (uint8_t *)std::coroutine_handle<promise_type>::from_promise(*this).address(); return {}; }
        XC_INLINE void return_value(T v) const noexcept { *(T *)ctx->ret = v; }
        void unhandled_exception() const noexcept {}
    };
};

// A coroutine call. The caller is suspended first, which leaves everything it needs in
// its frame, and then calls the child like a function. The call returns only when the
// child has finished. If the child suspends, the native stack is dropped, and the
// trampoline resumes the caller from its frame once the child is done.
template <class F, class T> struct Call {
    F f; Ctx *c;
    XC_INLINE bool await_ready() const noexcept { return false; }
    template <class P> XC_INLINE bool await_suspend(std::coroutine_handle<P> self) noexcept {
        c->caller = self.address(); f(); return xc_never(); }
    XC_INLINE T await_resume() const noexcept { return *(T *)c->ret; }
};
template <class F> XC_INLINE inline auto xc_call(Ctx &c, F f) { return Call<F, typename decltype(f())::value_type>{ f, &c }; }
#define XCALL(call)  (co_await xc_call(c, [&]() XC_INLINE { return call; }))      // `c` is the task's Ctx
#define XPOINT(ctx)  co_await SafePoint{ {ctx} }
#define XRET         co_return
#endif  // XC_PLAIN
#endif

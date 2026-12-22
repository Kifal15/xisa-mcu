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
//   The only ISA-specific words in a suspended frame are the resume/destroy
//   code pointers in its header. Every resume/destroy function carries its
//   module-wide index as LLVM prefix data (one word before the entry point),
//   and each image has an index -> address table in the same order. A frame
//   that was last run on the other ISA is recognised by its code address and
//   fixed up lazily, just before it is resumed. Migrating a task is therefore
//   O(1) in call depth: only ownership moves; frames deeper in the chain are
//   fixed when (and if) they are returned to.
//
// Rules for task code
//   - first parameter is Ctx&; call other tasks with XCALL(f(ctx, ...));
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
struct suspend_always {
    bool await_ready() const noexcept { return false; }
    void await_suspend(coroutine_handle<>) const noexcept {}
    void await_resume() const noexcept {}
};
}  // namespace std

struct PromiseBase {
    Ctx  *ctx;
    void *cont = nullptr;          // caller's frame
    void *out  = nullptr;          // result slot inside the caller's frame

    // LIFO arena: coroutine frames of one task nest like stack frames.
    struct Hdr { Ctx *c; uint32_t size; };
    static void *push(Ctx &c, size_t n) {
        uint32_t need = (uint32_t)((n + sizeof(Hdr) + 7u) & ~7u);
        uint8_t *b = c.sp;
        if (b + need > c.limit) __builtin_trap();
        c.sp = b + need;
        Hdr *h = (Hdr *)b; h->c = &c; h->size = need;
        if (++c.depth > c.max_depth) c.max_depth = c.depth;
        uint32_t used = (uint32_t)(c.sp - c.base);
        if (used > c.max_bytes) c.max_bytes = used;
        return b + sizeof(Hdr);
    }
    static void pop(void *p) {
        Hdr *h = (Hdr *)((uint8_t *)p - sizeof(Hdr));
        h->c->sp -= h->size; h->c->depth--;
    }
    struct Final {                 // return to caller: hand control to the trampoline
        bool await_ready() const noexcept { return false; }
        template <class P> void await_suspend(std::coroutine_handle<P> h) const noexcept {
            PromiseBase &pr = h.promise();
            pr.ctx->leaf = pr.cont;
            h.destroy();
        }
        void await_resume() const noexcept {}
    };
    std::suspend_always initial_suspend() const noexcept { return {}; }
    Final final_suspend() const noexcept { return {}; }
    void unhandled_exception() const noexcept {}
};

template <class T> struct [[nodiscard]] Task {
    struct promise_type : PromiseBase {
        template <class... A> promise_type(Ctx &c, A &&...) { ctx = &c; }
        template <class... A> static void *operator new(size_t n, Ctx &c, A &&...) { return push(c, n); }
        static void operator delete(void *p, size_t) { pop(p); }
        Task get_return_object() { return Task{std::coroutine_handle<promise_type>::from_promise(*this)}; }
        void return_value(T v) { *(T *)out = v; }
    };
    std::coroutine_handle<promise_type> h;
    explicit Task(std::coroutine_handle<promise_type> x) : h(x) {}
    Task(const Task &) = delete;
    Task &operator=(const Task &) = delete;

    struct Awaiter {               // lives in the caller's frame across the call
        std::coroutine_handle<promise_type> child;
        T value;
        bool await_ready() const noexcept { return false; }
        template <class P> void await_suspend(std::coroutine_handle<P> self) noexcept {
            promise_type &c = child.promise();
            c.cont = self.address(); c.out = &value;
            c.ctx->leaf = child.address();
        }
        T await_resume() noexcept { return value; }
    };
    Awaiter operator co_await() && { return Awaiter{h, T{}}; }
};

struct SafePoint {
    Ctx &c;
    bool await_ready() const noexcept {
        c.points++;
        uint32_t y = c.yield;
        if (y == 2) return (int32_t)(c.points - c.deadline) < 0;
        return __builtin_expect(y == 0, 1);
    }
    template <class P> void await_suspend(std::coroutine_handle<P> h) const noexcept { c.leaf = h.address(); }
    void await_resume() const noexcept {}
};
#define XCALL(call)  (co_await (call))
#define XPOINT(ctx)  co_await SafePoint{ctx}
#define XRET         co_return
#endif  // XC_PLAIN
#endif

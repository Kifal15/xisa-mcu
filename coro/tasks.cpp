// Task module: compiled ONCE to LLVM IR, then lowered by both backends.
// Same source builds as plain functions with -DXC_PLAIN (overhead baseline).
#include "xcoro.hpp"
#ifndef XC_BUF_BASE
#define XC_BUF_BASE 0x20068000u            // shared SRAM work buffers
#endif

static inline uint32_t f2u(float f) { return __builtin_bit_cast(uint32_t, f); }
static inline uint32_t rotl(uint32_t v, int r) { return (v << r) | (v >> (32 - r)); }
static inline uint32_t lcg(uint32_t &s) { return s = s * 1664525u + 1013904223u; }

// With -DXC_COARSE only the outer levels of each recursion are coroutines and the
// small subproblems are ordinary functions, as we recommend for real code. The
// caller tests the cut-off, so no frame is created for a call that ends in a leaf.
#ifdef XC_COARSE
#define LCALL(cond, leaf, call) ((cond) ? (leaf) : XCALL(call))
#else
#define LCALL(cond, leaf, call) XCALL(call)
#endif

// HOT marks a piece of code that runs between two safe points. CoroSplit reloads a
// value that lives across a suspension in every basic block that uses it, and since
// the frame may alias any other memory, later passes cannot move such a load out of
// a loop. A HOT function receives these values once, as arguments. It stays a call
// until the coroutines have been split; retarget.py then lets both back-ends inline it.
#ifdef XC_PLAIN
#define HOT __attribute__((always_inline)) static inline
#define HOT_BIG static                      // here the compiler decides
#else
#define HOT __attribute__((noinline)) static
#define HOT_BIG HOT
#endif

// Problem sizes: queens n; qsort n; fft n, log2 n, leaf; expr repetitions; sha256 blocks; pipeline n, rounds
#if defined(XC_SMALL)                       // short tasks for fault-injection campaigns
enum { N_QU = 6, N_QS = 300, N_FFT = 64, LG_FFT = 6, N_LEAF = 8, N_EX = 5, N_SHA = 12, N_PI = 64, R_PI = 3 };
#else
enum { N_QU = 7, N_QS = 1500, N_FFT = 256, LG_FFT = 8, N_LEAF = 32, N_EX = 24, N_SHA = 64, N_PI = 256, R_PI = 12 };
#endif

// ---- 1. N-queens: deep recursion, integer ----------------------------------
enum : uint32_t { QALL = (1u << N_QU) - 1u };
#ifdef XC_COARSE
static uint32_t queens_leaf(uint32_t cols, uint32_t l, uint32_t r) {
    if (cols == QALL) return 1u;
    uint32_t n = 0;
    for (uint32_t free = QALL & ~(cols | l | r); free;) { uint32_t bit = free & (0u - free); free ^= bit; n += queens_leaf(cols | bit, (l | bit) << 1, (r | bit) >> 1); }
    return n;
}
#endif
static Task<uint32_t> queens(Ctx &c, uint32_t cols, uint32_t l, uint32_t r) {
    if (cols == QALL) XRET 1u;
    uint32_t n = 0;
    for (uint32_t free = QALL & ~(cols | l | r); free;) {
        uint32_t bit = free & (0u - free);
        free ^= bit;
        XPOINT(c);
        n += LCALL(true, queens_leaf(cols | bit, (l | bit) << 1, (r | bit) >> 1), queens(c, cols | bit, (l | bit) << 1, (r | bit) >> 1));
    }
    XRET n;
}

// ---- 2. Quicksort: recursion plus in-place shared data ---------------------
struct Cut { int i, j; };
HOT Cut partition(uint32_t *a, int lo, int hi) {
    uint32_t p = a[(lo + hi) >> 1]; int i = lo, j = hi;
    while (i <= j) {
        while (a[i] < p) i++;
        while (a[j] > p) j--;
        if (i <= j) { uint32_t t = a[i]; a[i] = a[j]; a[j] = t; i++; j--; }
    }
    return { i, j };
}
HOT void insertion_sort(uint32_t *a, int lo, int hi) {
    for (int i = lo + 1; i <= hi; i++) {
        uint32_t v = a[i]; int j = i - 1;
        while (j >= lo && a[j] > v) { a[j + 1] = a[j]; j--; }
        a[j + 1] = v;
    }
}
#ifdef XC_COARSE
static int qsort_leaf(uint32_t *a, int lo, int hi) {
    while (hi - lo > 12) {
        Cut k = partition(a, lo, hi);
        if (k.j - lo < hi - k.i) { qsort_leaf(a, lo, k.j); lo = k.i; } else { qsort_leaf(a, k.i, hi); hi = k.j; }
    }
    insertion_sort(a, lo, hi);
    return 0;
}
#endif
static Task<int> qsort_rec(Ctx &c, uint32_t *a, int lo, int hi) {
    while (hi - lo > 12) {
        XPOINT(c);
        Cut k = partition(a, lo, hi);
        if (k.j - lo < hi - k.i) { (void)LCALL(k.j - lo < 128, qsort_leaf(a, lo, k.j), qsort_rec(c, a, lo, k.j)); lo = k.i; }
        else                     { (void)LCALL(hi - k.i < 128, qsort_leaf(a, k.i, hi), qsort_rec(c, a, k.i, hi)); hi = k.j; }
    }
    insertion_sort(a, lo, hi);
    XRET 0;
}

// ---- 3. Recursive radix-2 FFT, single-precision float ----------------------
struct cf { float re, im; };
extern const float xc_sin_tab[10];          // sin(pi/2^k), k = 0..9
const float xc_sin_tab[10] = { 0.0f, 1.0f, 0.70710678f, 0.38268343f, 0.19509032f, 0.09801714f,
                               0.04906767f, 0.02454123f, 0.01227154f, 0.00613588f };
HOT void split(const cf *x, cf *tmp, int h) { for (int i = 0; i < h; i++) { tmp[i] = x[2 * i]; tmp[i + h] = x[2 * i + 1]; } }
HOT_BIG void butterflies(cf *x, const cf *tmp, int h, float s, float s2) {
    float wr = 1.0f, wi = 0.0f, k = 2.0f * s2 * s2;
    for (int i = 0; i < h; i++) {
        cf a = tmp[i], b = tmp[i + h];
        float tr = b.re * wr - b.im * -wi, ti = b.re * -wi + b.im * wr;
        x[i]     = { a.re + tr, a.im + ti };
        x[i + h] = { a.re - tr, a.im - ti };
        float nr = wr - (k * wr + s * wi), ni = wi - (k * wi - s * wr);
        wr = nr; wi = ni;
    }
}
#ifdef XC_COARSE
static int fft_leaf(cf *x, cf *tmp, int n, int lg) {
    if (n == 1) return 0;
    int h = n >> 1;
    split(x, tmp, h);
    fft_leaf(tmp, x, h, lg - 1); fft_leaf(tmp + h, x + h, h, lg - 1);
    butterflies(x, tmp, h, xc_sin_tab[lg - 1], xc_sin_tab[lg]);
    return 0;
}
#endif
static Task<int> fft(Ctx &c, cf *x, cf *tmp, int n, int lg) {
    if (n == 1) XRET 0;
    XPOINT(c);
    int h = n >> 1;
    split(x, tmp, h);
    (void)LCALL(h <= N_LEAF, fft_leaf(tmp, x, h, lg - 1), fft(c, tmp, x, h, lg - 1));
#ifdef XC_COARSE
    XPOINT(c);                              // a leaf call does not suspend; keep the gap short on Hazard3
#endif
    (void)LCALL(h <= N_LEAF, fft_leaf(tmp + h, x + h, h, lg - 1), fft(c, tmp + h, x + h, h, lg - 1));
    const float *tab = xc_sin_tab;          // pointer into module data, live across XPOINT
    XPOINT(c);
    butterflies(x, tmp, h, tab[lg - 1], tab[lg]);
    XRET 0;
}

// ---- 4. Recursive-descent expression evaluator: control-heavy --------------
struct Lex { const char *p; };
HOT int32_t number(Lex &x) { int32_t v = 0; while (*x.p >= '0' && *x.p <= '9') v = v * 10 + (*x.p++ - '0'); return v; }
#ifdef XC_COARSE
static int32_t expr_leaf(Lex &x);
static int32_t factor_leaf(Lex &x) {
    if (*x.p == '(') { x.p++; int32_t v = expr_leaf(x); x.p++; return v; }
    return number(x);
}
static int32_t term_leaf(Lex &x) {
    int32_t v = factor_leaf(x);
    for (;;) {
        if (*x.p == '*') { x.p++; v = (int32_t)((uint32_t)v * (uint32_t)factor_leaf(x)); }
        else if (*x.p == '%') { x.p++; int32_t d = factor_leaf(x); v = d ? v % d : v; }
        else return v;
    }
}
static int32_t expr_leaf(Lex &x) {
    int32_t v = term_leaf(x);
    for (;;) {
        if (*x.p == '+') { x.p++; v = (int32_t)((uint32_t)v + (uint32_t)term_leaf(x)); }
        else if (*x.p == '-') { x.p++; v = (int32_t)((uint32_t)v - (uint32_t)term_leaf(x)); }
        else return v;
    }
}
#endif
#ifndef XC_COARSE                           // the coarse build calls expr_leaf from the root
static Task<int32_t> expr(Ctx &c, Lex &x);
static Task<int32_t> factor(Ctx &c, Lex &x) {
    if (*x.p == '(') { x.p++; int32_t v = XCALL(expr(c, x)); x.p++; XRET v; }
    XRET number(x);
}
static Task<int32_t> term(Ctx &c, Lex &x) {
    int32_t v = XCALL(factor(c, x));
    for (;;) {
        if (*x.p == '*') { x.p++; v = (int32_t)((uint32_t)v * (uint32_t)XCALL(factor(c, x))); }
        else if (*x.p == '%') { x.p++; int32_t d = XCALL(factor(c, x)); v = d ? v % d : v; }
        else XRET v;
    }
}
static Task<int32_t> expr(Ctx &c, Lex &x) {
    XPOINT(c);
    int32_t v = XCALL(term(c, x));
    for (;;) {
        if (*x.p == '+') { x.p++; v = (int32_t)((uint32_t)v + (uint32_t)XCALL(term(c, x))); }
        else if (*x.p == '-') { x.p++; v = (int32_t)((uint32_t)v - (uint32_t)XCALL(term(c, x))); }
        else XRET v;
    }
}
#endif
extern const char xc_src[];                 // module data: pointer held in Lex across calls
const char xc_src[] = "((12+7)*(3-(4*5)))%1009+(8*(7+(6*(5+(4*(3+(2*(1+9))))))))-((17%5)*(23+(19*(11-(13%7)))))"
                      "+(((((((1+2)*3)+4)*5)+6)*7)+8)*9-(100-(90-(80-(70-(60-(50-(40-(30-(20-10)))))))))";

// ---- 5. SHA-256 over a buffer: bit manipulation, large live state ----------
extern const uint32_t xc_k256[64];
const uint32_t xc_k256[64] = {
 0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
 0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
 0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
 0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2 };
#define RR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))
HOT void sha_block(uint32_t *h, const uint32_t *m) {
    uint32_t w[16], v[8];
    for (int i = 0; i < 16; i++) w[i] = m[i];
    for (int i = 0; i < 8; i++) v[i] = h[i];
    for (int i = 0; i < 64; i++) {
        if (i >= 16) {
            uint32_t a = w[(i + 1) & 15], e = w[(i + 14) & 15];
            w[i & 15] += (RR(a, 7) ^ RR(a, 18) ^ (a >> 3)) + w[(i + 9) & 15] + (RR(e, 17) ^ RR(e, 19) ^ (e >> 10));
        }
        uint32_t t1 = v[7] + (RR(v[4], 6) ^ RR(v[4], 11) ^ RR(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + xc_k256[i] + w[i & 15];
        uint32_t t2 = (RR(v[0], 2) ^ RR(v[0], 13) ^ RR(v[0], 22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
        v[7] = v[6]; v[6] = v[5]; v[5] = v[4]; v[4] = v[3] + t1; v[3] = v[2]; v[2] = v[1]; v[1] = v[0]; v[0] = t1 + t2;
    }
    for (int i = 0; i < 8; i++) h[i] += v[i];
}
static Task<uint32_t> sha256(Ctx &c, const uint32_t *m, int blocks) {
    uint32_t h[8] = { 0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19 };
    for (int b = 0; b < blocks; b++, m += 16) { XPOINT(c); sha_block(h, m); }
    uint32_t r = 0; for (int i = 0; i < 8; i++) r = rotl(r, 5) ^ h[i];
    XRET r;
}

// ---- 6. Mixed float/integer pipeline (filter then encode) ------------------
struct Biquad { float y1, y2; };
HOT Biquad biquad(float *x, int n, Biquad s) {
    for (int i = 0; i < n; i++) {
        float y = 0.2929f * x[i] + 0.5858f * s.y1 - 0.1716f * s.y2;
        s.y2 = s.y1; s.y1 = y; x[i] = y + 0.5f;
    }
    return s;
}
HOT uint32_t crc_bits(const float *x, int n, uint32_t crc) {
    for (int i = 0; i < n; i++) {
        crc ^= f2u(x[i]);
        for (int k = 0; k < 32; k++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return crc;
}
static Task<uint32_t> pipeline(Ctx &c, float *x, int n, int rounds) {
    uint32_t crc = 0xFFFFFFFFu; Biquad s = { 0, 0 };
    for (int r = 0; r < rounds; r++) {
        XPOINT(c); s = biquad(x, n, s);         // filter (float)
        XPOINT(c); crc = crc_bits(x, n, crc);   // CRC over the bits (integer)
    }
    XRET crc;
}

#ifdef XC_DMR
// ---- 7. Float limiter: compiles to VSEL on the Cortex-M33 (redundancy tests only)
static Task<uint32_t> limiter(Ctx &c, float *x, int n, int rounds) {
    float peak = 0.0f, gain = 1.75f; uint32_t acc = 0;
    for (int r = 0; r < rounds; r++) {
        XPOINT(c);
        for (int i = 0; i < n; i++) {
            float y = x[i] * gain;
            y = y > 4.0f ? 4.0f : y; y = y < -4.0f ? -4.0f : y;
            float m = y < 0.0f ? -y : y; peak = m > peak ? m : peak * 0.996f;
            x[i] = y - 0.125f * x[(i + 1) & (n - 1)]; acc = rotl(acc, 1) ^ f2u(x[i]);
        }
        gain = peak > 3.0f ? gain * 0.75f : gain * 1.25f;
    }
    XRET acc ^ f2u(peak);
}
#endif

// ---- Roots -----------------------------------------------------------------
#ifdef XC_LONG                              // similar task lengths for the makespan experiment
#ifndef XC_REPSET
#define XC_REPSET 12, 5, 2, 2, 5, 1
#endif
static const int xc_reps[6] = { XC_REPSET };
#ifdef XC_REPS_RUNTIME                      // hw/: one image for all workloads, the table is changed after loading (0 allowed)
#define XC_REPS(k) (*(const volatile int *)&xc_reps[k])
#else
#define XC_REPS(k) xc_reps[k]
#endif
#else
#define XC_REPS(k) 1
#endif
enum { K_QUEENS = 0, K_QSORT, K_FFT, K_EXPR, K_SHA, K_PIPE,
#ifdef XC_DMR
       K_LIMIT,
#endif
       K_COUNT };
HOT void fill_int(uint32_t *a, int n, uint32_t s) { for (int i = 0; i < n; i++) a[i] = lcg(s); }
HOT void fill_cf(cf *x, int n, uint32_t s) { for (int i = 0; i < n; i++) x[i] = { (float)(int32_t)(lcg(s) >> 20) * 0.001f, 0.0f }; }
HOT void fill_float(float *x, int n, uint32_t s) { for (int i = 0; i < n; i++) x[i] = (float)(int32_t)(lcg(s) >> 22) * 0.01f; }
HOT uint32_t digest_sorted(const uint32_t *a, int n) { uint32_t r = 0; for (int i = 0; i < n; i++) r = rotl(r, 1) ^ a[i] ^ (i && a[i - 1] > a[i] ? 0xDEADu : 0u); return r; }
HOT uint32_t digest_cf(const cf *x, int n) { uint32_t r = 0; for (int i = 0; i < n; i++) r = rotl(r, 3) ^ f2u(x[i].re) ^ rotl(f2u(x[i].im), 7); return r; }
static Task<int> root(Ctx &c, int kind, uint8_t *buf) {
    uint32_t acc = 0;
    for (int rep = 0; rep < XC_REPS(kind); rep++) {
    uint32_t s = 12345u + (uint32_t)(kind + rep * 16), r = 0;
    switch (kind) {
    case K_QUEENS: r = XCALL(queens(c, 0, 0, 0)); break;
    case K_QSORT: {
        uint32_t *a = (uint32_t *)buf; int n = N_QS;
        fill_int(a, n, s);
        (void)XCALL(qsort_rec(c, a, 0, n - 1));
        r = digest_sorted(a, n);
        break; }
    case K_FFT: {
        cf *x = (cf *)buf, *t = x + N_FFT;
        fill_cf(x, N_FFT, s);
        (void)XCALL(fft(c, x, t, N_FFT, LG_FFT));
        r = digest_cf(x, N_FFT);
        break; }
    case K_EXPR:
#ifdef XC_COARSE
        for (int i = 0; i < N_EX; i++) { XPOINT(c); Lex x{ xc_src }; r = rotl(r, 3) + (uint32_t)expr_leaf(x); }
#else
        for (int i = 0; i < N_EX; i++) { Lex x{ xc_src }; r = rotl(r, 3) + (uint32_t)XCALL(expr(c, x)); }
#endif
        break;
    case K_SHA: {
        uint32_t *m = (uint32_t *)buf;
        fill_int(m, N_SHA * 16, s);
        r = XCALL(sha256(c, m, N_SHA)); break; }
    case K_PIPE: {
        float *x = (float *)buf;
        fill_float(x, N_PI, s);
        r = XCALL(pipeline(c, x, N_PI, R_PI)); break; }
#ifdef XC_DMR
    case K_LIMIT: {
        float *x = (float *)buf;
        for (int i = 0; i < 64; i++) x[i] = (float)(int32_t)(lcg(s) >> 20) * 0.002f - 4.0f;
        r = XCALL(limiter(c, x, 64, 8)); break; }
#endif
    }
    acc = rep ? rotl(acc, 9) ^ r : r;
    }
    c.result = acc;
    XRET 0;
}

extern "C" const char *xc_name(int k) {
    switch (k) { case 0: return "queens  "; case 1: return "qsort   "; case 2: return "fft-f32 ";
                 case 3: return "expr    "; case 4: return "sha256  ";
#ifdef XC_DMR
                 case 6: return "limiter ";
#endif
                 default: return "pipeline"; } }
#ifdef XC_DMR                               // bytes of the task buffer in use
extern "C" uint32_t xc_buf_len(int k) {
    static const uint32_t n[] = { 0, N_QS * 4, N_FFT * 16, 0, N_SHA * 64, N_PI * 4, 256 };
    return n[k];
}
#endif

#ifdef XC_PLAIN
extern "C" uint32_t xc_plain_run(Ctx *c, int kind, uint8_t *buf) { root(*c, kind, buf); return c->result; }
#else
#include "xrun.hpp"
#endif

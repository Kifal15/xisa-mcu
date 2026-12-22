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
// small subproblems are ordinary functions, as we recommend for real code.
#ifdef XC_COARSE
#define LEAF(cond, call) if (cond) XRET call
#else
#define LEAF(cond, call) ((void)0)
#endif

// ---- 1. N-queens: deep recursion, integer ----------------------------------
#ifdef XC_COARSE
static uint32_t queens_leaf(uint32_t all, uint32_t cols, uint32_t l, uint32_t r) {
    if (cols == all) return 1u;
    uint32_t n = 0;
    for (uint32_t free = all & ~(cols | l | r); free;) { uint32_t bit = free & (0u - free); free ^= bit; n += queens_leaf(all, cols | bit, (l | bit) << 1, (r | bit) >> 1); }
    return n;
}
#endif
static Task<uint32_t> queens(Ctx &c, uint32_t all, uint32_t cols, uint32_t l, uint32_t r) {
    LEAF(cols, queens_leaf(all, cols, l, r));
    if (cols == all) XRET 1u;
    uint32_t n = 0;
    for (uint32_t free = all & ~(cols | l | r); free;) {
        uint32_t bit = free & (0u - free);
        free ^= bit;
        XPOINT(c);
        n += XCALL(queens(c, all, cols | bit, (l | bit) << 1, (r | bit) >> 1));
    }
    XRET n;
}

// ---- 2. Quicksort: recursion plus in-place shared data ---------------------
#ifdef XC_COARSE
static int qsort_leaf(uint32_t *a, int lo, int hi) {
    while (hi - lo > 12) {
        uint32_t p = a[(lo + hi) >> 1]; int i = lo, j = hi;
        while (i <= j) { while (a[i] < p) i++; while (a[j] > p) j--; if (i <= j) { uint32_t t = a[i]; a[i] = a[j]; a[j] = t; i++; j--; } }
        if (j - lo < hi - i) { qsort_leaf(a, lo, j); lo = i; } else { qsort_leaf(a, i, hi); hi = j; }
    }
    for (int i = lo + 1; i <= hi; i++) { uint32_t v = a[i]; int j = i - 1; while (j >= lo && a[j] > v) { a[j + 1] = a[j]; j--; } a[j + 1] = v; }
    return 0;
}
#endif
static Task<int> qsort_rec(Ctx &c, uint32_t *a, int lo, int hi) {
    LEAF(hi - lo < 128, qsort_leaf(a, lo, hi));
    while (hi - lo > 12) {
        XPOINT(c);
        uint32_t p = a[(lo + hi) >> 1]; int i = lo, j = hi;
        while (i <= j) {
            while (a[i] < p) i++;
            while (a[j] > p) j--;
            if (i <= j) { uint32_t t = a[i]; a[i] = a[j]; a[j] = t; i++; j--; }
        }
        if (j - lo < hi - i) { (void)XCALL(qsort_rec(c, a, lo, j)); lo = i; }
        else                 { (void)XCALL(qsort_rec(c, a, i, hi)); hi = j; }
    }
    for (int i = lo + 1; i <= hi; i++) {
        uint32_t v = a[i]; int j = i - 1;
        while (j >= lo && a[j] > v) { a[j + 1] = a[j]; j--; }
        a[j + 1] = v;
    }
    XRET 0;
}

// ---- 3. Recursive radix-2 FFT, single-precision float ----------------------
struct cf { float re, im; };
extern const float xc_sin_tab[10];          // sin(pi/2^k), k = 0..9
const float xc_sin_tab[10] = { 0.0f, 1.0f, 0.70710678f, 0.38268343f, 0.19509032f, 0.09801714f,
                               0.04906767f, 0.02454123f, 0.01227154f, 0.00613588f };
static void butterflies(cf *x, const cf *tmp, int h, float s, float s2) {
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
    for (int i = 0; i < h; i++) { tmp[i] = x[2 * i]; tmp[i + h] = x[2 * i + 1]; }
    fft_leaf(tmp, x, h, lg - 1); fft_leaf(tmp + h, x + h, h, lg - 1);
    butterflies(x, tmp, h, xc_sin_tab[lg - 1], xc_sin_tab[lg]);
    return 0;
}
#endif
static Task<int> fft(Ctx &c, cf *x, cf *tmp, int n, int lg) {
    LEAF(n <= 32, fft_leaf(x, tmp, n, lg));
    if (n == 1) XRET 0;
    XPOINT(c);
    int h = n >> 1;
    for (int i = 0; i < h; i++) { tmp[i] = x[2 * i]; tmp[i + h] = x[2 * i + 1]; }
    (void)XCALL(fft(c, tmp, x, h, lg - 1));
    (void)XCALL(fft(c, tmp + h, x + h, h, lg - 1));
    const float *tab = xc_sin_tab;          // pointer into module data, live across XPOINT
    XPOINT(c);
    butterflies(x, tmp, h, tab[lg - 1], tab[lg]);
    XRET 0;
}

// ---- 4. Recursive-descent expression evaluator: control-heavy --------------
struct Lex { const char *p; };
#ifdef XC_COARSE
static int32_t expr_leaf(Lex &x);
static int32_t factor_leaf(Lex &x) {
    if (*x.p == '(') { x.p++; int32_t v = expr_leaf(x); x.p++; return v; }
    int32_t v = 0;
    while (*x.p >= '0' && *x.p <= '9') v = v * 10 + (*x.p++ - '0');
    return v;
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
static Task<int32_t> expr(Ctx &c, Lex &x);
static Task<int32_t> factor(Ctx &c, Lex &x) {
    if (*x.p == '(') { x.p++; int32_t v = XCALL(expr(c, x)); x.p++; XRET v; }
    int32_t v = 0;
    while (*x.p >= '0' && *x.p <= '9') v = v * 10 + (*x.p++ - '0');
    XRET v;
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
    LEAF(true, expr_leaf(x));
    int32_t v = XCALL(term(c, x));
    for (;;) {
        if (*x.p == '+') { x.p++; v = (int32_t)((uint32_t)v + (uint32_t)XCALL(term(c, x))); }
        else if (*x.p == '-') { x.p++; v = (int32_t)((uint32_t)v - (uint32_t)XCALL(term(c, x))); }
        else XRET v;
    }
}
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
static Task<uint32_t> sha256(Ctx &c, const uint32_t *m, int blocks) {
    uint32_t h[8] = { 0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19 };
    for (int b = 0; b < blocks; b++, m += 16) {
        XPOINT(c);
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
    uint32_t r = 0; for (int i = 0; i < 8; i++) r = rotl(r, 5) ^ h[i];
    XRET r;
}

// ---- 6. Mixed float/integer pipeline (filter then encode) ------------------
static Task<uint32_t> pipeline(Ctx &c, float *x, int n, int rounds) {
    uint32_t crc = 0xFFFFFFFFu; float y1 = 0, y2 = 0;
    for (int r = 0; r < rounds; r++) {
        XPOINT(c);
        for (int i = 0; i < n; i++) {        // biquad (float)
            float y = 0.2929f * x[i] + 0.5858f * y1 - 0.1716f * y2;
            y2 = y1; y1 = y; x[i] = y + 0.5f;
        }
        XPOINT(c);
        for (int i = 0; i < n; i++) {        // CRC over the bits (integer)
            crc ^= f2u(x[i]);
            for (int k = 0; k < 32; k++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    XRET crc;
}

// ---- Roots -----------------------------------------------------------------
#ifdef XC_LONG                              // similar task lengths for the makespan experiment
#ifndef XC_REPSET
#define XC_REPSET 12, 5, 2, 2, 5, 1
#endif
static const int xc_reps[6] = { XC_REPSET };
#define XC_REPS(k) xc_reps[k]
#else
#define XC_REPS(k) 1
#endif
enum { K_QUEENS = 0, K_QSORT, K_FFT, K_EXPR, K_SHA, K_PIPE, K_COUNT };
static Task<int> root(Ctx &c, int kind, uint8_t *buf) {
    uint32_t acc = 0;
    for (int rep = 0; rep < XC_REPS(kind); rep++) {
    uint32_t s = 12345u + (uint32_t)(kind + rep * 16), r = 0;
    switch (kind) {
    case K_QUEENS: r = XCALL(queens(c, (1u << 7) - 1, 0, 0, 0)); break;
    case K_QSORT: {
        uint32_t *a = (uint32_t *)buf; int n = 1500;
        for (int i = 0; i < n; i++) a[i] = lcg(s);
        (void)XCALL(qsort_rec(c, a, 0, n - 1));
        for (int i = 0; i < n; i++) r = rotl(r, 1) ^ a[i] ^ (i && a[i - 1] > a[i] ? 0xDEADu : 0u);
        break; }
    case K_FFT: {
        cf *x = (cf *)buf, *t = x + 256;
        for (int i = 0; i < 256; i++) x[i] = { (float)(int32_t)(lcg(s) >> 20) * 0.001f, 0.0f };
        (void)XCALL(fft(c, x, t, 256, 8));
        for (int i = 0; i < 256; i++) r = rotl(r, 3) ^ f2u(x[i].re) ^ rotl(f2u(x[i].im), 7);
        break; }
    case K_EXPR:
        for (int i = 0; i < 24; i++) { Lex x{ xc_src }; r = rotl(r, 3) + (uint32_t)XCALL(expr(c, x)); }
        break;
    case K_SHA: {
        uint32_t *m = (uint32_t *)buf;
        for (int i = 0; i < 1024; i++) m[i] = lcg(s);
        r = XCALL(sha256(c, m, 64)); break; }
    case K_PIPE: {
        float *x = (float *)buf;
        for (int i = 0; i < 256; i++) x[i] = (float)(int32_t)(lcg(s) >> 22) * 0.01f;
        r = XCALL(pipeline(c, x, 256, 12)); break; }
    }
    acc = rep ? rotl(acc, 9) ^ r : r;
    }
    c.result = acc;
    XRET 0;
}

extern "C" const char *xc_name(int k) {
    switch (k) { case 0: return "queens  "; case 1: return "qsort   "; case 2: return "fft-f32 ";
                 case 3: return "expr    "; case 4: return "sha256  "; default: return "pipeline"; } }

#ifdef XC_PLAIN
extern "C" uint32_t xc_plain_run(Ctx *c, int kind, uint8_t *buf) { root(*c, kind, buf); return c->result; }
#else
#include "xrun.hpp"
#endif

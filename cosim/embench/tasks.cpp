// Embench programs as migratable tasks: one coroutine per program, one frame per task.
// The programs' own C functions stay ordinary functions; only the outer loops are coroutines.
#include "../../coro/xcoro.hpp"
#define ITER(p) extern "C" int emb_##p##_iter(void); \
    static Task<int> T_##p(Ctx &c, int n) { int r = 0; for (int i = 0; i < n; i++) { XPOINT(c); r = emb_##p##_iter(); } c.result = (uint32_t)r; XRET 0; }
ITER(mont64) ITER(crc32) ITER(edn) ITER(huffbench) ITER(matmult) ITER(minver) ITER(aes) ITER(sha256)
ITER(nsichneu) ITER(sglib) ITER(slre) ITER(statemate) ITER(ud)

extern "C" {
void emb_cubic_known(int *, double *); void emb_cubic_solve(double, double, double, double, int *, double *);
void emb_nbody_offset(void); double emb_nbody_energy(void); int emb_nbody_ok(double);
void emb_st_fill(int); void emb_st_mean(int, double *); void emb_st_var(int, double, double *, double *); void emb_st_corr(double, double);
void emb_picojpeg_start(void); int emb_picojpeg_mcu(void);
void emb_qrduino_frame(void); void emb_qrduino_fill(void); unsigned emb_qrduino_try(int); void emb_qrduino_reset(void); void emb_qrduino_end(int, int); void emb_qrduino_free(void);
void emb_wikisort_seed(void); void emb_wikisort_fill(int); void emb_wikisort_sort(void);
}
static Task<int> T_cubic(Ctx &c, int n) {
    for (int i = 0; i < n; i++) {
        int solutions; double output[48] = {0};
        XPOINT(c); emb_cubic_known(&solutions, output);
        for (double a1 = 1; a1 < 3; a1++) for (double b1 = 10; b1 > 8; b1--) for (double c1 = 5; c1 < 6; c1 += 0.5) for (double d1 = -1; d1 > -3; d1--) {
            XPOINT(c); emb_cubic_solve(a1, b1, c1, d1, &solutions, output); }
    }
    c.result = 0; XRET 0;
}
static Task<int> T_nbody(Ctx &c, int n) {
    double tot_e = 0.0;
    for (int j = 0; j < n; j++) {
        XPOINT(c); emb_nbody_offset(); tot_e = 0.0;
        for (int i = 0; i < 100; ++i) { XPOINT(c); tot_e += emb_nbody_energy(); }
    }
    c.result = (uint32_t)emb_nbody_ok(tot_e); XRET 0;
}
static Task<int> T_st(Ctx &c, int n) {
    for (int i = 0; i < n; i++) {
        double mean[2], var, stddev;
        for (int b = 0; b < 2; b++) {
            XPOINT(c); emb_st_fill(b);
            XPOINT(c); emb_st_mean(b, &mean[b]);
            XPOINT(c); emb_st_var(b, mean[b], &var, &stddev); }
        XPOINT(c); emb_st_corr(mean[0], mean[1]);
    }
    c.result = 0; XRET 0;
}
static Task<int> T_picojpeg(Ctx &c, int n) {
    for (int i = 0; i < n; i++) { XPOINT(c); emb_picojpeg_start(); for (;;) { XPOINT(c); if (emb_picojpeg_mcu()) break; } }
    c.result = 0; XRET 0;
}
static Task<int> T_qrduino(Ctx &c, int n) {
    for (int r = 0; r < n; r++) {                               // the mask loop is that of qrencode()
        XPOINT(c); emb_qrduino_frame(); emb_qrduino_fill();
        unsigned mindem = 30000; int best = 0, i;
        for (i = 0; i < 8; i++) {
            XPOINT(c); unsigned badness = emb_qrduino_try(i);
            if (badness < mindem) { mindem = badness; best = i; }
            if (best == 7) break;
            emb_qrduino_reset();
        }
        emb_qrduino_end(best != i, best); emb_qrduino_free();
    }
    c.result = 0; XRET 0;
}
static Task<int> T_wikisort(Ctx &c, int n) {
    for (int i = 0; i < n; i++) { emb_wikisort_seed(); for (int t = 0; t < 9; t++) { XPOINT(c); emb_wikisort_fill(t); XPOINT(c); emb_wikisort_sort(); } }
    c.result = 0; XRET 0;
}

#include "emb_sel.h"                        // EMB_LIST(X): X(slot, program, repetitions)
static Task<int> root(Ctx &c, int kind, uint8_t *) {
    switch (kind) {
#define X(k, p, n) case k: return T_##p(c, n);
    EMB_LIST(X)
#undef X
    }
    __builtin_unreachable();
}
#include "../../coro/xrun.hpp"

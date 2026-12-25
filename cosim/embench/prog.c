/* Embench-IoT 1.0 programs, sources unmodified, each source file compiled on its own as the suite
 * prescribes:   -DEMB=<name> -DFILE_<name>_<n>
 *   -DXC_PLAIN   ordinary build: emb_<name>_body(n) is the program's own benchmark loop
 *   otherwise    the pieces that the coroutine in tasks.cpp runs between safe points
 * They are appended to the file whose static functions they call. */
#define CPU_MHZ 1
#include "support.h"
#define CAT_(a, b, c) a##b##c
#define CAT(a, b, c) CAT_(a, b, c)
#define E(f) CAT(emb_, EMB, _##f)
/* The programs carve aligned structures out of these char arrays. */
#define HEAP8(n) static char heap[n] __attribute__((aligned(8)));

#if defined(FILE_mont64_0)
#include "aha-mont64/mont64.c"
#elif defined(FILE_crc32_0)
#include "crc32/crc_32.c"
#elif defined(FILE_cubic_0)
#include "cubic/basicmath_small.c"
#elif defined(FILE_cubic_1)
#include "cubic/libcubic.c"
#elif defined(FILE_edn_0)
#include "edn/libedn.c"
#elif defined(FILE_huffbench_0)
HEAP8(8192)
#include "huffbench/libhuffbench.c"
#elif defined(FILE_matmult_0)
#include "matmult-int/matmult-int.c"
#elif defined(FILE_minver_0)
#include "minver/libminver.c"
#elif defined(FILE_nbody_0)
#include "nbody/nbody.c"
#elif defined(FILE_aes_0)
#include "nettle-aes/nettle-aes.c"
#elif defined(FILE_sha256_0)
#include "nettle-sha256/nettle-sha256.c"
#elif defined(FILE_nsichneu_0)
#include "nsichneu/libnsichneu.c"
#elif defined(FILE_picojpeg_0)
#include "picojpeg/picojpeg_test.c"
#elif defined(FILE_picojpeg_1)
#include "picojpeg/libpicojpeg.c"
#elif defined(FILE_qrduino_0)
HEAP8(8192)
#include "qrduino/qrtest.c"
#elif defined(FILE_qrduino_1)
#include "qrduino/qrencode.c"
#elif defined(FILE_qrduino_2)
#include "qrduino/qrframe.c"
#elif defined(FILE_sglib_0)
HEAP8(8192)
#include "sglib-combined/combined.c"
#elif defined(FILE_slre_0)
#include "slre/libslre.c"
#elif defined(FILE_st_0)
#include "st/libst.c"
#elif defined(FILE_statemate_0)
#include "statemate/libstatemate.c"
#elif defined(FILE_ud_0)
#include "ud/libud.c"
#elif defined(FILE_wikisort_0)
#include "wikisort/libwikisort.c"
#else
#include "beebsc.c"
#define NOT_MAIN
#endif
#if defined(FILE_cubic_1) || defined(FILE_picojpeg_1) || defined(FILE_qrduino_1) || defined(FILE_qrduino_2)
#define NOT_MAIN
#endif

#ifndef NOT_MAIN
void E(init)(void) { initialise_benchmark(); }
int E(verify)(int r) { return verify_benchmark(r) != 0; }
#endif
#if defined(XC_PLAIN)
#ifndef NOT_MAIN
int E(body)(int n) { return benchmark_body(n); }
#endif

/* Programs whose single iteration is long: benchmark_body split where its source has a call
 * or a loop. The same functions run in the same order on the same data; the loop variables
 * that cross a safe point live in the coroutine. */
#elif defined(FILE_cubic_0)
void emb_cubic_known(int *solutions, double *output) {
    double a1 = 1.0, b1 = -10.5, c1 = 32.0, d1 = -30.0, a2 = 1.0, b2 = -4.5, c2 = 17.0, d2 = -30.0;
    double a3 = 1.0, b3 = -3.5, c3 = 22.0, d3 = -31.0, a4 = 1.0, b4 = -13.7, c4 = 1.0, d4 = -35.0;
    SolveCubic(a1, b1, c1, d1, solutions, output); soln_cnt0 = *solutions; memcpy(res0, output, 3 * sizeof(res0[0]));
    SolveCubic(a2, b2, c2, d2, solutions, output); soln_cnt1 = *solutions; res1 = output[0];
    SolveCubic(a3, b3, c3, d3, solutions, output); SolveCubic(a4, b4, c4, d4, solutions, output);
}
void emb_cubic_solve(double a, double b, double c, double d, int *solutions, double *output) { SolveCubic(a, b, c, d, solutions, output); }
#elif defined(FILE_nbody_0)
void emb_nbody_offset(void) { offset_momentum(solar_bodies, BODIES_SIZE); }
double emb_nbody_energy(void) { return bodies_energy(solar_bodies, BODIES_SIZE); }
int emb_nbody_ok(double tot_e) { return double_eq_beebs(tot_e, -16.907516382852478); }
#elif defined(FILE_st_0)
void emb_st_fill(int b) { if (!b) InitSeed(); Initialize(b ? ArrayB : ArrayA); }
void emb_st_mean(int b, double *m) { Calc_Sum_Mean(b ? ArrayB : ArrayA, b ? &SumB : &SumA, m); }
void emb_st_var(int b, double m, double *v, double *s) { Calc_Var_Stddev(b ? ArrayB : ArrayA, m, v, s); }
void emb_st_corr(double ma, double mb) { Calc_LinCorrCoef(ArrayA, ArrayB, ma, mb); }
#elif defined(FILE_picojpeg_0)
/* The decoder keeps the address of its input callback in a global. That address is specific to
 * the ISA, so it is stored again before every step. */
void emb_picojpeg_start(void) { jpeg_off = 0; pjpeg_decode_init(&pInfo, pjpeg_need_bytes_callback, 0, 0); }
void emb_picojpeg_callback(pjpeg_need_bytes_callback_t);
int emb_picojpeg_mcu(void) { emb_picojpeg_callback(pjpeg_need_bytes_callback); return pjpeg_decode_mcu() == PJPG_NO_MORE_BLOCKS; }
#elif defined(FILE_picojpeg_1)
void emb_picojpeg_callback(pjpeg_need_bytes_callback_t f) { g_pNeedBytesCallback = f; }
#elif defined(FILE_qrduino_0)
void emb_qrduino_frame(void) {                                  /* benchmark_body up to qrencode */
    encode = "http://www.mageec.com"; size = 22;
    init_heap_beebs((void *)heap, HEAP_SIZE);
    initeccsize(1, size); memcpy(strinbuf, encode, size); initframe();
}
void emb_qrduino_free(void) { freeframe(); freeecc(); }
#elif defined(FILE_qrduino_1)                                    /* qrencode, split at its mask loop */
void emb_qrduino_fill(void) { stringtoqr(); fillframe(); memcpy(strinbuf, qrframe, WD * WDB); }
unsigned emb_qrduino_try(int m) { applymask(m); return badcheck(); }
void emb_qrduino_reset(void) { memcpy(qrframe, strinbuf, WD * WDB); }
void emb_qrduino_end(int redo, int best) { if (redo) applymask(best); addfmt(best); }
#elif defined(FILE_wikisort_0)
void emb_wikisort_seed(void) { srand_beebs(0); }
void emb_wikisort_fill(int t) {
    static const TestCasePtr test_cases[9] = { TestingPathological, TestingRandom, TestingMostlyDescending, TestingMostlyAscending,
        TestingAscending, TestingDescending, TestingEqual, TestingJittered, TestingMostlyEqual };
    for (long index = 0; index < max_size; index++) { Test item; item.value = test_cases[t](index, max_size); item.index = index; array1[index] = item; }
}
void emb_wikisort_sort(void) { WikiSort(array1, max_size, TestCompare); }
#elif !defined(NOT_MAIN)
int E(iter)(void) { return benchmark_body(1); }
#endif

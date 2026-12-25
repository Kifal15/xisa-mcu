/* Hooks of cosim/fw.c for the Embench tasks. */
#include "emb.h"
#define TASK_INIT() emb_core_init()
#define TASK_RESET(k) emb_reset(k)
#define xc_name(k) emb[k].name
/* A run is correct if the program's own check passes, its result equals that of a native host run,
 * and all its variables end up with the same values as after the first run (Arm alone). */
static uint32_t state0[XC_NTASK], state0_set;
static int emb_ok(int k) {
    uint32_t n, s = emb_state(k, &n); int r = (int)XCS->t[k].result;
    if (!((state0_set >> k) & 1u)) { state0[k] = s; state0_set |= 1u << k; }
    return emb[k].verify(r) && (uint32_t)r == (uint32_t)xc_ref[k] && s == state0[k];
}
#define TASK_OK(k) emb_ok(k)
#ifdef FW_SCAN
/* At every safe point, on both cores: does the state that moves contain code addresses besides the two in the frame header? */
typedef struct { uint32_t n[2], data[XC_NTASK], frame[XC_NTASK], at[XC_NTASK][2]; } scan_t;
#define SCAN ((volatile scan_t *)(XISA_SHARED_BASE + 0xF00u))
static void ps(const char *s); static void pd(uint32_t v);
static void emb_scan_task(int k) {
    uint32_t s = 0, d = 0, f; (void)emb_state(k, &d);
    if (d > SCAN->data[k]) { SCAN->data[k] = d; SCAN->at[k][0] = emb_scan_at[0]; SCAN->at[k][1] = emb_scan_at[1]; }
    f = emb_scan((const uint32_t *)XCS->t[k].base, (const uint32_t *)XCS->t[k].sp, &s); SCAN->n[XS_SELF]++;
    if (f > SCAN->frame[k]) SCAN->frame[k] = f;
}
#define TASK_SCAN(k) emb_scan_task(k)
#define TASK_SCAN_REPORT() do { ps("states scanned "); pd(SCAN->n[0]); ps(" + "); pd(SCAN->n[1]); ps("\n"); \
    for (int k = 0; k < XC_NTASK; k++) { ps("scan "); ps(xc_name(k)); ps(" migrations "); pd(XCS->t[k].migrations); ps(" frame bytes "); pd(XCS->t[k].max_bytes); \
        ps(" code addresses: frame "); pd(SCAN->frame[k]); ps(" variables "); pd(SCAN->data[k]); for (uint32_t j = 0; j < SCAN->data[k] && j < 2; j++) { ps(" at "); pd(SCAN->at[k][j]); } ps("\n"); } } while (0)
#else
#define TASK_SCAN(k) ((void)0)
#define TASK_SCAN_REPORT() ((void)0)
#endif

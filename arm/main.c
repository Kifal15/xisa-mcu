/* Arm Cortex-M33 image: coordinator.
 *   Part 1 (M1): boot handshake + zero-copy offload through the ring.
 *   Part 2 (M3/M4): cross-ISA runtime scenarios with live task migration;
 *   every migrated run must reproduce the single-ISA results bit-for-bit. */
#include "../shared/xrt.h"
#define U 0x40070000u

static void send(uint32_t op, uint32_t a0, uint32_t a1, uint32_t seq) {
    xisa_msg_t m = { op, a0, a1, seq };
    while (!xisa_push(&XRT->to_rv, &m)) { }
}
static xisa_msg_t recv(void) {
    xisa_msg_t m;
    while (!xisa_pop(&XRT->to_arm, &m)) { }
    return m;
}
enum { OP_PING = 1, OP_CRC32 = 2 };

static const char *const SCEN[] = { "arm-only", "rv-only", "ping-pong(k=1)", "ping-pong(k=3)", "affinity" };
static const uint32_t KINDS[3] = { TK_CRC, TK_FIR, TK_MIX };
static const char *const KNAME[4] = { "", "CRC32 ", "FIR-f32", "MIX   " };

static uint32_t ref[3];

static int run_scenario(int s) {
    xrt_shared_t *x = XRT;
    xrt_fill_inputs();
    x->ntasks = 0;
    x->safepoints[0] = x->safepoints[1] = 0;
    x->policy = (s == 2 || s == 3) ? POL_PINGPONG : (s == 4 ? POL_AFFINITY : POL_NONE);
    x->pingpong_k = (s == 3) ? 3u : 1u;
    for (uint32_t i = 0; i < 3; i++) {
        uint32_t owner = (s == 1) ? ISA_RV : (s == 0 ? ISA_ARM : (i & 1u));
        if (s == 4) owner = ISA_ARM;               /* affinity moves it as needed */
        xrt_task_init(&x->task[i], KINDS[i], owner);
    }
    xisa_fence();
    x->ntasks = 3;
    x->epoch++;
    for (;;) {                                     /* Arm also does work */
        xrt_run_once(ISA_ARM);
        int all = 1;
        for (uint32_t i = 0; i < 3; i++) if (x->task[i].state != XT_DONE) all = 0;
        if (all) break;
    }
    xisa_fence();
    int ok = 1;
    uart_puts(U, "\r\n[M33] scenario: "); uart_puts(U, SCEN[s]); uart_puts(U, "\r\n");
    for (uint32_t i = 0; i < 3; i++) {
        xtask_t *t = &x->task[i];
        if (s == 0) ref[i] = t->result;
        int match = (t->result == ref[i]);
        ok &= match;
        uart_puts(U, "[M33]   "); uart_puts(U, KNAME[t->kind]);
        uart_puts(U, " result="); uart_hex(U, t->result);
        uart_puts(U, " migrations="); uart_dec(U, t->migrations);
        uart_puts(U, " steps arm/rv="); uart_dec(U, t->steps_on[ISA_ARM]);
        uart_putc(U, '/'); uart_dec(U, t->steps_on[ISA_RV]);
        uart_puts(U, match ? "  OK\r\n" : "  MISMATCH\r\n");
    }
    uart_puts(U, "[M33]   safe points arm/rv="); uart_dec(U, x->safepoints[0]);
    uart_putc(U, '/'); uart_dec(U, x->safepoints[1]); uart_puts(U, "\r\n");
    return ok;
}

int main(void) {
    uart_init(U);
    uart_puts(U, "[M33] boot: Arm Cortex-M33 core up\r\n");
    xrt_shared_t *x = XRT;
    uint8_t *raw = (uint8_t *)x;
    for (uint32_t i = 0; i < sizeof(*x); i++) raw[i] = 0;
    xisa_fence();
    x->magic = XISA_MAGIC;
    while (!x->rv_ready) { }
    uart_puts(U, "[M33] RISC-V core reported ready\r\n");

    /* ---- M1: ring + zero-copy offload ---- */
    send(OP_PING, 0x1234, 0, 1);
    xisa_msg_t r = recv();
    uart_puts(U, "[M33] PING reply arg0="); uart_hex(U, r.arg0); uart_puts(U, "\r\n");
    for (uint32_t i = 0; i < 1024; i++) x->data[i] = (uint8_t)(i * 7 + 3);
    uint32_t local = xisa_crc32(x->data, 1024);
    send(OP_CRC32, (uint32_t)(uintptr_t)x->data, 1024, 2);
    r = recv();
    uart_puts(U, "[M33] CRC32 on Arm   = "); uart_hex(U, local); uart_puts(U, "\r\n");
    uart_puts(U, "[M33] CRC32 on RISC-V= "); uart_hex(U, r.arg0); uart_puts(U, "\r\n");
    uart_puts(U, local == r.arg0 ? "[M33] RESULT: MATCH - cross-ISA offload OK\r\n"
                                 : "[M33] RESULT: MISMATCH\r\n");

    /* ---- M3/M4: live migration scenarios ---- */
    int all_ok = 1;
    for (int s = 0; s < 5; s++) all_ok &= run_scenario(s);
    uart_puts(U, all_ok ? "\r\n[M33] MIGRATION: ALL SCENARIOS MATCH single-ISA results\r\n"
                        : "\r\n[M33] MIGRATION: FAILURE\r\n");
    x->stop = 1;
    uart_puts(U, "[M33] done\r\n");
    return 0;
}

/* RISC-V (Hazard3-class) side: waits for the shared region, then serves
 * requests from the Arm core, reading payloads in place from shared SRAM. */
#include "../shared/xisa.h"
#define U 0x40078000u

int main(void) {
    uart_init(U);
    uart_puts(U, "[RV32] boot: RISC-V core up\r\n");
    xisa_shared_t *sh = XISA_SHARED;
    while (sh->magic != XISA_MAGIC) { }
    xisa_fence();
    sh->rv_ready = 1;
    uart_puts(U, "[RV32] shared region found, serving requests\r\n");

    for (;;) {
        xisa_msg_t m, r;
        while (!xisa_pop(&sh->to_rv, &m)) { }
        r.seq = m.seq; r.op = m.op; r.arg1 = 0;
        if (m.op == XISA_OP_PING) {
            r.arg0 = m.arg0 ^ 0xFFFFFFFFu;
        } else if (m.op == XISA_OP_CRC32) {
            r.arg0 = xisa_crc32((const uint8_t *)(uintptr_t)m.arg0, m.arg1);
            uart_puts(U, "[RV32] computed CRC32 over shared buffer\r\n");
        } else if (m.op == XISA_OP_STOP) {
            uart_puts(U, "[RV32] stop\r\n");
            break;
        } else continue;
        while (!xisa_push(&sh->to_arm, &r)) { }
    }
    return 0;
}

/* RISC-V (Hazard3-class) image: serves ring requests (M1) and runs the
 * cross-ISA scheduler loop, picking up tasks whenever it owns them. */
#include "../shared/xrt.h"
#define U 0x40078000u
enum { OP_PING = 1, OP_CRC32 = 2 };

int main(void) {
    uart_init(U);
    uart_puts(U, "[RV32] boot: RISC-V core up\r\n");
    xrt_shared_t *x = XRT;
    while (x->magic != XISA_MAGIC) { }
    xisa_fence();
    x->rv_ready = 1;
    uart_puts(U, "[RV32] shared region found, serving requests\r\n");
    while (!x->stop) {
        xisa_msg_t m, r;
        if (xisa_pop(&x->to_rv, &m)) {
            r.seq = m.seq; r.op = m.op; r.arg1 = 0;
            if (m.op == OP_PING) r.arg0 = m.arg0 ^ 0xFFFFFFFFu;
            else { r.arg0 = xisa_crc32((const uint8_t *)(uintptr_t)m.arg0, m.arg1);
                   uart_puts(U, "[RV32] computed CRC32 over shared buffer\r\n"); }
            while (!xisa_push(&x->to_arm, &r)) { }
        }
        xrt_run_once(ISA_RV);
    }
    uart_puts(U, "[RV32] stop\r\n");
    return 0;
}

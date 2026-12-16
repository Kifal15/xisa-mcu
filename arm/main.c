/* Arm Cortex-M33 side: initialises the shared region and offloads work
 * to the RISC-V core through the cross-ISA ring (zero-copy payload). */
#include "../shared/xisa.h"
#define U 0x40070000u

static void send(uint32_t op, uint32_t a0, uint32_t a1, uint32_t seq) {
    xisa_msg_t m = { op, a0, a1, seq };
    while (!xisa_push(&XISA_SHARED->to_rv, &m)) { }
}
static xisa_msg_t recv(void) {
    xisa_msg_t m;
    while (!xisa_pop(&XISA_SHARED->to_arm, &m)) { }
    return m;
}

int main(void) {
    uart_init(U);
    uart_puts(U, "[M33] boot: Arm Cortex-M33 core up\r\n");

    xisa_shared_t *sh = XISA_SHARED;
    uint8_t *raw = (uint8_t *)sh;
    for (uint32_t i = 0; i < sizeof(*sh); i++) raw[i] = 0;
    xisa_fence();
    sh->magic = XISA_MAGIC;

    while (!sh->rv_ready) { }
    uart_puts(U, "[M33] RISC-V core reported ready\r\n");

    send(XISA_OP_PING, 0x1234, 0, 1);
    xisa_msg_t r = recv();
    uart_puts(U, "[M33] PING reply arg0="); uart_hex(U, r.arg0); uart_puts(U, "\r\n");

    /* Fill payload in shared SRAM; RISC-V reads it in place (no copy). */
    for (uint32_t i = 0; i < 1024; i++) sh->data[i] = (uint8_t)(i * 7 + 3);
    uint32_t local = xisa_crc32(sh->data, 1024);
    send(XISA_OP_CRC32, (uint32_t)(uintptr_t)sh->data, 1024, 2);
    r = recv();
    uart_puts(U, "[M33] CRC32 on Arm   = "); uart_hex(U, local); uart_puts(U, "\r\n");
    uart_puts(U, "[M33] CRC32 on RISC-V= "); uart_hex(U, r.arg0); uart_puts(U, "\r\n");
    uart_puts(U, local == r.arg0 ? "[M33] RESULT: MATCH - cross-ISA offload OK\r\n"
                                 : "[M33] RESULT: MISMATCH\r\n");
    send(XISA_OP_STOP, 0, 0, 3);
    uart_puts(U, "[M33] done\r\n");
    return 0;
}

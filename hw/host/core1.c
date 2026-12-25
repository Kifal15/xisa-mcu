/* Core 1 with a chosen instruction set.
 *
 * Which processor sits behind core 1 is decided by OTP register ARCHSEL, which a core
 * samples when its reset is released (RP2350 datasheet 3.9; hardware/regs/otp.h). So:
 * hold core 1 in reset with the power-on state machine (PSM FRCE_OFF.PROC1, as
 * multicore_reset_core1() of the SDK does), write ARCHSEL, release, and check
 * ARCHSEL_STATUS. Both the Arm and the RISC-V boot ROM then park core 1 in the same
 * mailbox protocol (datasheet 5.3): it sends 0 and expects 0, 1, vector table, stack
 * pointer and entry point, echoing each word. On RISC-V the vector table goes to
 * mtvec (pico-bootrom-rp2350, riscv_bootrom_rt0.S, wait_for_vector).
 *
 * The weak point of mixed mode is how the waiting core wakes up. The RISC-V boot ROM
 * sleeps in h3.block until an unblock event arrives. The datasheet describes SEV
 * between two Arm cores (3.3) and h3.unblock between two RISC-V cores (3.4), but does
 * not say that SEV from an Arm core wakes a Hazard3 core. If the normal protocol gets
 * no answer, method 2 needs no event: core 1's own h3.unblock after it has sent its 0
 * makes its next h3.block fall through (datasheet 3.4), so it looks at the mailbox
 * once before it sleeps. blind() puts all four words there at that moment. The moment
 * is a fixed number of cycles after reset, found by trying them in turn. */
#include "core1.h"
#include "pico/stdlib.h"
#include "hardware/structs/otp.h"
#include "hardware/structs/psm.h"
#include "hardware/structs/sio.h"
#include "hardware/sync.h"
#ifndef __riscv
#include "hardware/rcp.h"
#endif

uint32_t core1_blind_tries;
bool     core1_force_blind;

void core1_hold(void) {
    hw_set_bits(&psm_hw->frce_off, PSM_FRCE_OFF_PROC1_BITS);
    while (!(psm_hw->frce_off & PSM_FRCE_OFF_PROC1_BITS)) tight_loop_contents();
}
static void release(void) { hw_clear_bits(&psm_hw->frce_off, PSM_FRCE_OFF_PROC1_BITS); }
static void drain(void) { while (sio_hw->fifo_st & SIO_FIFO_ST_VLD_BITS) (void)sio_hw->fifo_rd; }
static bool pop(uint32_t *v, uint32_t us) {
    uint32_t t = time_us_32();
    while (!(sio_hw->fifo_st & SIO_FIFO_ST_VLD_BITS)) if (time_us_32() - t > us) return false;
    *v = sio_hw->fifo_rd; return true;
}
static bool push(uint32_t v, uint32_t us) {
    uint32_t t = time_us_32();
    while (!(sio_hw->fifo_st & SIO_FIFO_ST_RDY_BITS)) if (time_us_32() - t > us) return false;
    sio_hw->fifo_wr = v; __sev(); return true;
}
static bool handshake(const uint32_t *four) {
    const uint32_t seq[6] = { 0, 0, four[0], four[1], four[2], four[3] }; uint32_t r;
    for (int tries = 0, i = 0; i < 6;) {
        if (!seq[i]) { drain(); __sev(); }
        if (!push(seq[i], 1000) || !pop(&r, 1000)) { drain(); return false; }
        if (r == seq[i]) i++; else { i = 0; if (++tries > 20) return false; }
    }
    return true;
}

/* Release core 1, wait `turns` loop turns, write the four words back to back, and look
 * for core 1's echoes. From SRAM, so that the timing does not depend on the flash. */
static bool __no_inline_not_in_flash_func(blind)(const uint32_t *four, uint32_t turns) {
    uint32_t a = four[0], b = four[1], c = four[2], d = four[3], n = 0, r = 0;
    volatile uint32_t *wr = &sio_hw->fifo_wr, *off = hw_clear_alias(&psm_hw->frce_off);
    uint32_t irq = save_and_disable_interrupts();
    *off = PSM_FRCE_OFF_PROC1_BITS;
#ifdef __riscv
    __asm__ volatile("1: addi %0, %0, -1\n bnez %0, 1b" : "+r"(turns));
#else
    __asm__ volatile("1: subs %0, %0, #1\n bne 1b" : "+l"(turns) :: "cc");
#endif
    *wr = a; *wr = b; *wr = c; *wr = d;
    restore_interrupts(irq);
    const uint32_t want[5] = { 0, a, b, c, d };                /* what a core that starts sends back */
    for (uint32_t t = time_us_32(); time_us_32() - t < 30;)
        if (sio_hw->fifo_st & SIO_FIFO_ST_VLD_BITS) { r = sio_hw->fifo_rd; if (r == want[n]) n++; else n = r == 0; if (n == 5) return true; }
    return false;
}

const char *core1_start(bool riscv, uint32_t entry, uint32_t sp, uint32_t vectors) {
    const uint32_t four[4] = { 1, vectors, sp, entry }, want = riscv ? OTP_ARCHSEL_CORE1_BITS : 0; uint32_t v;
    core1_blind_tries = 0;
    core1_hold();
    otp_hw->archsel = (otp_hw->archsel_status & OTP_ARCHSEL_CORE0_BITS) | want;                 /* core 0 stays what it is */
    if ((otp_hw->archsel & OTP_ARCHSEL_CORE1_BITS) != want) return "ARCHSEL write ignored: this chip's OTP flags forbid that architecture";
    drain(); release();
    bool up = pop(&v, 20000);
#ifndef __riscv
    /* An Arm core 1 first waits until core 0 has given its redundancy coprocessor a salt
     * (datasheet 3.6.3.1). The boot ROM did that at power-on and the SDK relies on it
     * surviving a PSM reset, but not when core 1 was a RISC-V core in between. Writing a
     * salt twice is a fault, so do it only if core 1 stays silent. */
    if (!up && !riscv) { rcp_salt_core1_nodelay(0x5EED0000BADC0DEull ^ time_us_64()); __sev(); up = pop(&v, 20000); }
#endif
    if (!up) return "core 1 did not report from its boot ROM after the reset";
    if ((otp_hw->archsel_status & OTP_ARCHSEL_CORE1_BITS) != want) return "ARCHSEL_STATUS did not change: core 1 still has the old architecture";
    if (!core1_force_blind && handshake(four)) return 0;
    for (uint32_t round = 0; round < 3; round++)                                                 /* method 2 */
        for (uint32_t turns = 1; turns < 4000; turns++) {
            core1_blind_tries++;
            core1_hold(); drain();
            if (blind(four, turns)) return 0;
        }
    return "core 1 is alive but did not accept the start sequence: SEV may not wake a Hazard3 core, and the timed method failed as well";
}

/* Host program of the hardware kit. Runs from flash on core 0; its RAM is
 * 0x20020000-0x2003FFFF, which no payload uses. For every entry of runs[] it copies the
 * two images to SRAM, starts core 1 with the right instruction set, and calls the
 * core 0 image. All runs finish before USB is started, so nothing disturbs them; then
 * the whole log is printed over USB and UART0 every time a terminal connects.
 *
 * A run that hangs or faults is ended by the watchdog. The log is in RAM that the
 * start-up code does not clear, so after the reset the host reports it and goes on with
 * the next run. The number of the run is also in a watchdog scratch register, so that a
 * board that loses the RAM contents cannot hang in the same run for ever. */
#include <stdio.h>
#include <string.h>
#include "pico/stdlib.h"
#include "pico/stdio_usb.h"
#include "pico/stdio_uart.h"
#include "pico/stdio/driver.h"
#include "pico/bootrom.h"
#include "hardware/clocks.h"
#include "hardware/structs/otp.h"
#include "hardware/structs/sio.h"
#include "hardware/structs/sysinfo.h"
#include "hardware/structs/watchdog.h"
#include "hardware/sync.h"
#include "hardware/watchdog.h"
#include "core1.h"
#include "runs.h"
#include "../payload/xh.h"
#define SHARED      0x20040000u
#define SHARED_END  0x20060000u
#define RUN_LIMIT_MS 10000
#define MAGIC 0x584B4954u

typedef struct { uint32_t magic, build, next, failed, len; char text[48 * 1024]; } state_t;
static state_t __uninitialized_ram(st);

static void logs(const char *s) { stdio_uart.out_chars(s, (int)strlen(s)); while (*s && st.len < sizeof st.text - 1) st.text[st.len++] = *s++; st.text[st.len] = 0; }
static void logu(uint32_t v) { char b[12]; snprintf(b, sizeof b, "%lu", (unsigned long)v); logs(b); }
static void logx(uint32_t v) { char b[12]; snprintf(b, sizeof b, "0x%08lx", (unsigned long)v); logs(b); }
static void led(bool on) {
#ifdef PICO_DEFAULT_LED_PIN
    gpio_put(PICO_DEFAULT_LED_PIN, on);
#else
    (void)on;
#endif
}

static void copy_image(const img_t *m) {
    for (uint32_t s = 0; s < m->nseg; s++) { volatile uint32_t *d = (volatile uint32_t *)m->seg[s].addr; for (uint32_t i = 0; i < m->seg[s].words; i++) d[i] = m->seg[s].data[i]; }
}
/* The payload's own output, then how the run ended. */
static bool finish(const run_t *r, const char *status, uint32_t cycles) {
    static char line[XH_TEXT_MAX + 1]; uint32_t n = XH->len <= XH_TEXT_MAX ? XH->len : 0;
    for (uint32_t i = 0; i < n; i++) line[i] = XH_TEXT[i];
    line[n] = 0; logs(line); if (n && line[n - 1] != '\n') logs("\n");
    bool ok = !status && (strstr(line, "ALL OK") || strstr(line, "PAIR OK") || strstr(line, "SMOKE OK") || strstr(line, "MICRO OK"));
    if (status) { logs("#HW error "); logs(status); logs("\n"); }
    for (uint32_t c = 0; c < 2; c++) if (XH->fault[c][3] == 1) { logs("#HW fault core "); logu(c); logs(" cause "); logx(XH->fault[c][0]); logs(" pc "); logx(XH->fault[c][1]); logs(" address "); logx(XH->fault[c][2]); logs("\n"); }
    logs("#HW end "); logs(r->name); logs(ok ? " ok" : " FAILED"); logs(" cycles "); logu(cycles); if (core1_blind_tries) { logs(" timed-start-tries "); logu(core1_blind_tries); } logs("\n");
    if (!ok) st.failed++;
    return ok;
}
static void run(const run_t *r) {
    logs("#HW begin "); logs(r->name); logs("\n"); core1_hold(); core1_blind_tries = 0;
    for (volatile uint32_t *p = (volatile uint32_t *)SHARED; p < (volatile uint32_t *)SHARED_END; p++) *p = 0;           /* no flags left from the run before */
    XH->flag[0] = XH->flag[1] = 0; XH->len = 0; for (int i = 0; i < 8; i++) XH->fault[i / 4][i % 4] = 0;
    copy_image(r->img[0]); if (r->img[1]) copy_image(r->img[1]);
    for (uint32_t i = 0; i < r->npatch; i++) *(volatile uint32_t *)r->patch[i].addr = r->patch[i].value;
    watchdog_enable(RUN_LIMIT_MS, true);
    sio_hw->mtime_ctrl = SIO_MTIME_CTRL_EN_BITS | SIO_MTIME_CTRL_FULLSPEED_BITS;                                          /* clk_sys cycles; see plat_rp2350.h */
    sio_hw->mtime = 0; sio_hw->mtimeh = 0; sio_hw->mtime = 0;
    if (r->img[1]) { const img_t *m = r->img[1]; const char *e = core1_start(m->riscv, m->base | (m->riscv ? 0u : 1u), m->sp, m->base); if (e) { watchdog_disable(); core1_hold(); finish(r, e, 0); return; } }
    led(true);
    uint32_t irq = save_and_disable_interrupts();
#ifdef __riscv
    __asm__ volatile("fence rw, rw\n fence.i" ::: "memory");
#else
    __dsb(); __isb();
#endif
    ((void (*)(void))(r->img[0]->base | (r->img[0]->riscv ? 0u : 1u)))();
    uint32_t t = sio_hw->mtime, th = sio_hw->mtimeh;
    restore_interrupts(irq); watchdog_disable(); core1_hold(); led(false);
    finish(r, th ? "run longer than 2^32 cycles: times are wrong" : 0, t);
}
static void header(void) {
    uint32_t id = sysinfo_hw->chip_id, khz = frequency_count_khz(CLOCKS_FC0_SRC_VALUE_CLK_SYS);
    logs("#HW xisa-hw 1 kit "); logs(kit_name); logs(" build "); logx(build_id); logs(" runs "); logu(nruns); logs("\n#HW chip_id "); logx(id); logs(" revision-field "); logu(id >> 28); logs(" rom "); logu(rp2350_rom_version());
#ifdef __riscv
    logs(" core0 riscv");
#else
    logs(" core0 arm");
#endif
    logs(" clk_sys_hz "); logu(clock_get_hz(clk_sys)); logs(" measured_khz "); logu(khz); logs(" archsel_status "); logu(otp_hw->archsel_status); logs("\n");
}
static void measure(void) {
    while (st.next < nruns) { watchdog_hw->scratch[0] = MAGIC; watchdog_hw->scratch[1] = st.next; run(&runs[st.next]); st.next++; }
    watchdog_hw->scratch[0] = 0;
    logs("#HW done runs "); logu(nruns); logs(" failed "); logu(st.failed); logs("\n");
}
static void fresh(void) { st.magic = MAGIC; st.build = build_id; st.next = st.failed = st.len = 0; header(); }

int main(void) {
    bool hung = watchdog_enable_caused_reboot() && watchdog_hw->scratch[0] == MAGIC && watchdog_hw->scratch[1] < nruns;
    bool kept = st.magic == MAGIC && st.build == build_id && st.next < nruns && st.len < sizeof st.text;
#ifdef PICO_DEFAULT_LED_PIN
    gpio_init(PICO_DEFAULT_LED_PIN); gpio_set_dir(PICO_DEFAULT_LED_PIN, GPIO_OUT);
#endif
    stdio_uart_init();
    if (!hung || !kept) fresh();
    if (hung) {
        if (!kept) { st.next = watchdog_hw->scratch[1]; logs("#HW error the log before this point was lost in the reset\n"); XH->len = 0; }
        finish(&runs[st.next], "no end within the time limit, or a fault: reset by the watchdog", 0); st.next++;
    }
    measure();
    stdio_usb_init();
    bool was = false; uint32_t n = 0;
    for (;; n++) {
        bool now = stdio_usb_connected(); int c = getchar_timeout_us(0);
        led(st.failed ? (n / 5) % 2 : (n / 50) % 2);                /* slow blink: finished; fast blink: finished, something failed */
        if (now && !was) sleep_ms(300);
        if ((now && !was) || c == 'p') { for (uint32_t i = 0; i < st.len; i++) { if (st.text[i] == '\n') putchar_raw('\r'); putchar_raw(st.text[i]); } printf("\r\n#HW keys: p print again, r run again, b restart as USB drive\r\n"); stdio_flush(); }
        was = now;
        if (c == 'b') { sleep_ms(100); reset_usb_boot(0, 0); }
        if (c == 'r') { printf("#HW running again; the port closes and comes back\r\n"); stdio_flush(); sleep_ms(200); st.magic = 0; watchdog_reboot(0, 0, 10); for (;;) tight_loop_contents(); }
        sleep_ms(10);
    }
}

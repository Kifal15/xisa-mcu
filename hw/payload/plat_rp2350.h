/* Platform layer for the RP2350: clock, alarm, console and end of run.
 * Included by coro/xworker.h in place of the co-simulator's devices, so that the
 * tasks, the runtime, the scheduler and the experiment are the same source.
 *
 * Clock: the SIO machine timer MTIME counting clk_sys cycles (MTIME_CTRL.FULLSPEED).
 *   One counter for both cores, read in a single bus access. The host sets it to 0
 *   before a run and a run is shorter than 2^32 cycles (28 s), so MTIMEH stays 0.
 * Alarm: MTIMECMP. Each core has its own copy and its own interrupt, which stays
 *   asserted while MTIME >= MTIMECMP: an alarm set too late still fires. It is IRQ 29
 *   on the Cortex-M33 and the machine timer interrupt on Hazard3. The handler (in
 *   start_*.S) stores 1 to *flag. */
#ifndef PLAT_RP2350_H
#define PLAT_RP2350_H
#include <stdint.h>
#include "xh.h"
#define SIO_(o)        (*(volatile uint32_t *)(0xD0000000u + (o)))
#define SIO_CPUID      SIO_(0x000u)
#define SIO_MTIME      SIO_(0x1B0u)
#define SIO_MTIMECMP   SIO_(0x1B8u)
#define SIO_MTIMECMPH  SIO_(0x1BCu)

#define XC_TIMER                       /* tells coro/xworker.h that the alarm is asynchronous */
#define XS_TMASK 0xFFFFFFFFu
#if defined(__arm__)
#define XS_SELF 0u
#else
#define XS_SELF 1u
#endif
static inline void     xs_timer_init(void) { }
static inline uint32_t xs_now(void) { return SIO_MTIME; }
static inline void     xs_alarm(volatile uint32_t *flag, uint32_t when) {
    SIO_MTIMECMPH = 0xFFFFFFFFu;       /* off */
    XH->flag[XS_SELF] = flag;
    if (flag) { SIO_MTIMECMP = when; SIO_MTIMECMPH = 0; }
}

/* Console: a buffer that the host prints after the run. Nothing is sent while the
 * cores are working, so output cannot disturb a measurement. */
static inline void pc(char c) { uint32_t n = XH->len; if (n < XH_TEXT_MAX) { XH_TEXT[n] = c; XH->len = n + 1; } }
void xh_exit(void) __attribute__((noreturn));      /* start_*.S: back to the host on core 0 */
static inline void plat_exit(void) { xh_exit(); }
#endif

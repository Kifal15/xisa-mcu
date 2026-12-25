/* Console and end of run in the co-simulator: two words it polls every cycle. */
#ifndef PLAT_COSIM_H
#define PLAT_COSIM_H
#define CHAROUT (*(volatile uint32_t *)0x20081ff8u)
#define DONE    (*(volatile uint32_t *)0x20081ff4u)
static inline void pc(char c) { while (CHAROUT) { } CHAROUT = (uint32_t)(uint8_t)c | 0x100u; }
static inline void plat_exit(void) { while (CHAROUT) { } DONE = 0x444F4E45u; for (;;) { } }
#endif

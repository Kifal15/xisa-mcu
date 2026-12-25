/* Start core 1 of the RP2350 with a chosen instruction set.
 * Returns 0, or a message that says which step failed. */
#ifndef CORE1_H
#define CORE1_H
#include <stdbool.h>
#include <stdint.h>
void core1_hold(void);                                   /* keep core 1 in reset */
const char *core1_start(bool riscv, uint32_t entry, uint32_t sp, uint32_t vectors);
extern uint32_t core1_blind_tries;                       /* > 0: the last start needed the second method */
extern bool     core1_force_blind;                       /* test: skip the first method */
#endif

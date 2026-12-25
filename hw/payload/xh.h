/* Control block shared by the host program (flash) and the payloads (SRAM), in SRAM8
 * and SRAM9, which nothing else uses. start_arm.S and start_rv.S use the offsets. */
#ifndef XH_H
#define XH_H
#define XH_BASE       0x20081E00
#define XH_FLAG       0        /* alarm flag address, one per core */
#define XH_HOST_SP    8        /* core 0: the host's stack pointer */
#define XH_LEN        12
#define XH_FAULT      16       /* per core: cause, pc, address, 1 if valid */
#define XH_TEXT_BASE  0x20080000
#define XH_TEXT_MAX   0x1E00
#ifndef __ASSEMBLER__
#include <stdint.h>
typedef struct { volatile uint32_t *volatile flag[2]; volatile uint32_t host_sp, len, fault[2][4]; } xh_t;
_Static_assert(__builtin_offsetof(xh_t, host_sp) == XH_HOST_SP && __builtin_offsetof(xh_t, len) == XH_LEN && __builtin_offsetof(xh_t, fault) == XH_FAULT, "offsets for the assembly files");
#define XH      ((xh_t *)XH_BASE)
#define XH_TEXT ((volatile char *)XH_TEXT_BASE)
#endif
#endif

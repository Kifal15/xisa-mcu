#ifndef XB_RESULT_H
#define XB_RESULT_H
#include <stdint.h>
#define XB_MAGIC 0x58424e43u  /* "XBNC" */
typedef struct {
    volatile uint32_t magic;
    volatile uint32_t done;
    volatile uint32_t cycles;
    volatile uint32_t verify_ok;
    volatile uint32_t nextra;          /* optional extra result words */
    volatile uint32_t extra[11];
} xb_result_t;
extern xb_result_t __xb_result[];
#define XB_RESULT (&__xb_result[0])
#endif

/* Shared definitions used by BOTH the Arm and RISC-V images.
 * Everything here must be ISA-neutral C: fixed-width types, explicit layout. */
#ifndef XISA_H
#define XISA_H
#include <stdint.h>

#define XISA_SHARED_BASE   0x20080000u   /* RP2350 SRAM8: shared region */
#define XISA_MAGIC         0x58495341u   /* "XISA" */

/* Single-producer/single-consumer ring: works with plain loads/stores plus
 * fences, so it needs no cross-ISA atomics (portable to real RP2350 SRAM). */
#define XISA_RING_SLOTS    16u

typedef struct {
    uint32_t op;        /* request opcode */
    uint32_t arg0;      /* e.g. pointer into shared SRAM (zero-copy) */
    uint32_t arg1;      /* e.g. length */
    uint32_t seq;
} xisa_msg_t;

typedef struct {
    volatile uint32_t head;   /* written by producer only */
    volatile uint32_t tail;   /* written by consumer only */
    xisa_msg_t slot[XISA_RING_SLOTS];
} xisa_ring_t;

typedef struct {
    volatile uint32_t magic;       /* set by Arm when shared area initialised */
    volatile uint32_t rv_ready;    /* set by RISC-V when it is up */
    xisa_ring_t to_rv;             /* Arm -> RISC-V requests */
    xisa_ring_t to_arm;            /* RISC-V -> Arm replies */
    uint8_t  data[2048];           /* zero-copy payload area */
} xisa_shared_t;

#define XISA_SHARED ((xisa_shared_t *)XISA_SHARED_BASE)

enum { XISA_OP_PING = 1, XISA_OP_CRC32 = 2, XISA_OP_STOP = 0xFF };

/* Compiler + memory barriers, per ISA. */
#if defined(__arm__)
#define xisa_fence() __asm__ volatile("dmb" ::: "memory")
#elif defined(__riscv)
#define xisa_fence() __asm__ volatile("fence rw,rw" ::: "memory")
#endif

static inline int xisa_push(xisa_ring_t *r, const xisa_msg_t *m) {
    uint32_t h = r->head;
    if (h - r->tail == XISA_RING_SLOTS) return 0;       /* full */
    r->slot[h % XISA_RING_SLOTS] = *m;
    xisa_fence();                                        /* payload before index */
    r->head = h + 1;
    return 1;
}

static inline int xisa_pop(xisa_ring_t *r, xisa_msg_t *m) {
    uint32_t t = r->tail;
    if (t == r->head) return 0;                          /* empty */
    xisa_fence();
    *m = r->slot[t % XISA_RING_SLOTS];
    xisa_fence();
    r->tail = t + 1;
    return 1;
}

/* Bitwise CRC32 (IEEE), identical C on both ISAs -> results must match. */
static inline uint32_t xisa_crc32(const uint8_t *p, uint32_t n) {
    uint32_t c = 0xFFFFFFFFu;
    for (uint32_t i = 0; i < n; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & -(c & 1u));
    }
    return ~c;
}

/* Minimal PL011 output, shared by both images (base differs per core). */
#define PL011_DR  0x000
#define PL011_FR  0x018
#define PL011_LCRH 0x02C
#define PL011_CR  0x030
static inline void uart_init(uint32_t base) {
    *(volatile uint32_t *)(base + PL011_LCRH) = 0x70;    /* 8N1, FIFOs on */
    *(volatile uint32_t *)(base + PL011_CR) = 0x301;     /* UARTEN|TXE|RXE */
}
static inline void uart_putc(uint32_t base, char ch) {
    while (*(volatile uint32_t *)(base + PL011_FR) & (1u << 5)) { }
    *(volatile uint32_t *)(base + PL011_DR) = (uint32_t)ch;
}
static inline void uart_puts(uint32_t base, const char *s) { while (*s) uart_putc(base, *s++); }
static inline void uart_hex(uint32_t base, uint32_t v) {
    uart_puts(base, "0x");
    for (int i = 28; i >= 0; i -= 4) uart_putc(base, "0123456789abcdef"[(v >> i) & 0xF]);
}
#endif

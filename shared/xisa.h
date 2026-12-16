/* Shared definitions used by BOTH the Arm and RISC-V images.
 * Everything here must be ISA-neutral C: fixed-width types, explicit layout,
 * no pointers into either core's private stack. */
#ifndef XISA_H
#define XISA_H
#include <stdint.h>

/* Shared SRAM window (same physical addresses for both cores on RP2350).
 * 0x20060000..0x20081FFF : SRAM6/7 tail + SRAM8/9 = 136 KB. */
#ifndef XISA_SHARED_BASE
#define XISA_SHARED_BASE   0x20060000u
#endif
#define XISA_MAGIC         0x58495341u   /* "XISA" */

enum { ISA_ARM = 0, ISA_RV = 1 };

/* Compiler + memory barriers, per ISA. */
#if defined(__arm__)
#define xisa_fence() __asm__ volatile("dmb" ::: "memory")
#elif defined(__riscv)
#define xisa_fence() __asm__ volatile("fence rw,rw" ::: "memory")
#else
#define xisa_fence() __asm__ volatile("" ::: "memory")
#endif

/* ---- Single-producer/single-consumer message ring (milestone 1) -------- */
#define XISA_RING_SLOTS 16u
typedef struct { uint32_t op, arg0, arg1, seq; } xisa_msg_t;
typedef struct {
    volatile uint32_t head, tail;
    xisa_msg_t slot[XISA_RING_SLOTS];
} xisa_ring_t;

static inline int xisa_push(xisa_ring_t *r, const xisa_msg_t *m) {
    uint32_t h = r->head;
    if (h - r->tail == XISA_RING_SLOTS) return 0;
    r->slot[h % XISA_RING_SLOTS] = *m;
    xisa_fence();
    r->head = h + 1;
    return 1;
}
static inline int xisa_pop(xisa_ring_t *r, xisa_msg_t *m) {
    uint32_t t = r->tail;
    if (t == r->head) return 0;
    xisa_fence();
    *m = r->slot[t % XISA_RING_SLOTS];
    xisa_fence();
    r->tail = t + 1;
    return 1;
}

/* Bitwise CRC32 (IEEE): identical C on both ISAs -> identical results. */
static inline uint32_t xisa_crc32_update(uint32_t c, const uint8_t *p, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & -(c & 1u));
    }
    return c;
}
static inline uint32_t xisa_crc32(const uint8_t *p, uint32_t n) {
    return ~xisa_crc32_update(0xFFFFFFFFu, p, n);
}

/* ---- Minimal PL011 console --------------------------------------------- */
#define PL011_DR   0x000
#define PL011_FR   0x018
#define PL011_LCRH 0x02C
#define PL011_CR   0x030
static inline void uart_init(uint32_t base) {
    *(volatile uint32_t *)(base + PL011_LCRH) = 0x70;
    *(volatile uint32_t *)(base + PL011_CR) = 0x301;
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
static inline void uart_dec(uint32_t base, uint32_t v) {
    char b[11]; int i = 10; b[i] = 0;
    do { b[--i] = (char)('0' + v % 10); v /= 10; } while (v);
    uart_puts(base, &b[i]);
}
#endif

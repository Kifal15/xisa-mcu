/* Cortex-M33 timing micro-tests, to check the timing model of the co-simulator
 * against the chip. Same instruction sequences, addresses and method as
 * tools/picoem/check: micro.py (cost per loop iteration from 201 and 101 loops) and
 * ds_loops.py (sequences between two reads of DWT CYCCNT, empty sequence subtracted).
 * Linked at 0x20008000; the first group runs at 0x20000100 and 0x20001000. */
#include "../../coro/xworker.h"
static void ps(const char *s) { while (*s) pc(*s++); }
static void pd(uint32_t v) { char b[11]; int i = 10; b[i] = 0; do { b[--i] = (char)('0' + v % 10); v /= 10; } while (v); ps(b + i); }
#define H(a) ((volatile uint16_t *)(a))
#define W(a) (*(volatile uint32_t *)(a))
#define MB 0x20040000u
static const uint16_t stub[20] = { 0xB5F0,0x4D09,0x6828,0x2800,0xD0FC,0x2000,0x6028,0x68AE,0x68EF,0x4C06,0x2000,0x6020,0x47B0,0x3F01,0xD1FC,0x6820,0x6128,0x2001,0x6068,0xBDF0 };  /* last: return */
typedef struct { const char *name; uint16_t n, rep, code[8]; uint32_t r1; } case_t;   /* code[0..n-1], the last halfword rep times; r1: data address */
#define D 0x20000200u
static const case_t cs[] = {
    {"single_adds", 1, 1, {0x1840}, D}, {"back_to_back_alu", 1, 8, {0x1840}, D}, {"nop_chain_8", 1, 8, {0xBF00}, D}, {"push_2_min_cost", 2, 1, {0xB403, 0xBC03}, D},
    {"backward_branch_small", 0, 10, {0}, D}, {"backward_branch_large", 0, 150, {0}, D},
    {"ldr_ldr_same_bank", 6, 1, {0x4901, 0x6808, 0x4770, 0xBF00, 0x0200, 0x2000}, D}, {"ldr_ldr_diff_bank", 6, 1, {0x4901, 0x6808, 0x4770, 0xBF00, 0x0204, 0x2000}, D},
    {"ldm_8_reg", 6, 1, {0x4801, 0xE890, 0x1F0E, 0x4770, 0x0200, 0x2000}, D}, {"ldr_single", 1, 1, {0x6808}, D}, {"str_x4_sio", 1, 4, {0x6008}, 0xD0000054u} };
static uint32_t loops(uint32_t r1, uint32_t k) {
    W(MB + 4) = 0; W(MB + 8) = 0x20001001u; W(MB + 12) = k; W(MB) = 1; __asm__ volatile("dsb\n isb" ::: "memory");
    __asm__ volatile("mov r0, %0\n mov r1, %1\n blx r0" :: "r"(0x20000101u), "r"(r1) : "r0", "r1", "r2", "r3", "r8", "r9", "r10", "r11", "r12", "lr", "cc", "memory");
    return W(MB + 16);
}
#define SEQ(name, body) uint32_t name(void); __asm__( \
    " .text\n .globl " #name "\n .thumb_func\n" #name ":\n push {r4-r11,lr}\n ldr r7,=0xE0001000\n mov r1,#1\n vmov s0,r1\n vmov s1,r1\n vmov s2,r1\n mov r2,#3\n mov r4,#3\n mov r0,#5\n mov r3,#1\n nop.w\n b.w 9f\n .balign 16\n" \
    "9: ldr.w r8,[r7,#4]\n nop.w\n nop.w\n nop.w\n" body "\n nop.w\n ldr.w r9,[r7,#4]\n nop.w\n sub.w r0,r9,r8\n pop {r4-r11,pc}\n .pool\n");
#define R2(x) x x
#define R4(x) R2(x) R2(x)
#define R8(x) R4(x) R4(x)
SEQ(sq_empty, "")
SEQ(sq_loop, " .balign 4\n movs r3,#1\n movs r5,#100\n1: subs r5,r5,#1\n bne 1b\n")
SEQ(sq_loop2, " .balign 4\n movs r5,#100\n1: subs r5,r5,#1\n bne 1b\n")
SEQ(sq_loopmov, " .balign 4\n movs r5,#100\n1: subs r5,r5,#1\n mov r1,r2\n bne 1b\n")
SEQ(sq_addmla, " add.w r2,r0,r1,lsl #23\n mla r3,r4,r5,r2\n mov.w r9,r3\n")
SEQ(sq_vadd, R8(R2(" vadd.f32 s0,s0,s1\n")))
SEQ(sq_vaddi, R8(" vadd.f32 s0,s0,s1\n vadd.f32 s2,s2,s1\n"))
SEQ(sq_mla, R4(" mla r0,r1,r2,r3\n mla r3,r1,r2,r0\n"))
SEQ(sq_vmla, R8(" vmla.f32 s0,s1,s2\n"))
static const struct { const char *name; uint32_t (*f)(void); } sq[] = { {"loop_aligned", sq_loop}, {"loop_at_2_mod_4", sq_loop2}, {"loop_with_mov", sq_loopmov},
    {"add_mla_mov", sq_addmla}, {"vadd_dependent_x16", sq_vadd}, {"vadd_interleaved_x16", sq_vaddi}, {"mla_chain_x8", sq_mla}, {"vmla_same_acc_x8", sq_vmla} };
int main(void) {
    W(0xE000EDFCu) |= 1u << 24; W(0xE0001004u) = 0; W(0xE0001000u) |= 1u;           /* TRCENA, CYCCNT on */
    if (W(0xE0001000u) >> 25 & 1u) { ps("no cycle counter\nMICRO FAILED\n"); plat_exit(); }
    for (int i = 0; i < 20; i++) H(0x20000100u)[i] = stub[i];
    W(0x20000128u) = MB; W(0x2000012Cu) = 0xE0001004u; for (uint32_t a = 0x20000200u; a < 0x20000280u; a += 4) W(a) = 0;
    for (unsigned c = 0; c < sizeof cs / sizeof *cs; c++) {
        volatile uint16_t *p = H(0x20001000u); uint32_t v[2];
        if (cs[c].n) { for (int i = 0; i < cs[c].n; i++) *p++ = cs[c].code[i]; for (int i = 1; i < cs[c].rep; i++) *p++ = cs[c].code[cs[c].n - 1]; }
        else { int n = cs[c].rep; *p++ = (uint16_t)(0xE000 | n); *p++ = (uint16_t)(0xE000 | n); for (int i = 0; i < n; i++) *p++ = 0xBF00; *p++ = (uint16_t)(0xE000 | ((-n - 3) & 0x7FF)); }
        *p = 0x4770;
        for (int j = 0; j < 2; j++) { loops(cs[c].r1, 101); v[j] = loops(cs[c].r1, j ? 101 : 201); }
        ps("micro "); ps(cs[c].name); ps(" "); pd((v[0] - v[1] + 50u) / 100u); ps(" raw "); pd(v[0]); ps(" "); pd(v[1]); ps("\n");
    }
    uint32_t z = sq_empty(); z = sq_empty();
    for (unsigned i = 0; i < sizeof sq / sizeof *sq; i++) { sq[i].f(); uint32_t v = sq[i].f(); ps("micro "); ps(sq[i].name); ps(" "); pd(v - z); ps(" raw "); pd(v); ps(" "); pd(z); ps("\n"); }
    ps("MICRO OK\n"); plat_exit(); return 0;
}

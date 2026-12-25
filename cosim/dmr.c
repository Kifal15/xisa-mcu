/* Firmware for redundant execution (coro/xdmr.h). One source for both ISAs and
 * both cores: -DXD_ME=0 / -DXD_ME=1. The simulator writes the configuration
 * into XD_G before the start and reads the results from there. */
#include "../coro/xdmr.h"

static __attribute__((noreturn, used)) void crashed(uint32_t cause) {
    XD_SELF->t_end = XD_NOW(); XD_SELF->crash = 1u + cause; xisa_fence(); xd_halt();
}
#if defined(__arm__)
static __attribute__((naked)) void trap(void) { __asm__ volatile("ldr r0, =__stack_top\n mov sp, r0\n mrs r0, ipsr\n b crashed\n.ltorg\n"); }
static void trap_init(void) {
    static uint32_t vec[16] __attribute__((aligned(128)));
    for (int i = 0; i < 16; i++) vec[i] = (uint32_t)trap;
    *(volatile uint32_t *)0xE000ED08u = (uint32_t)vec; __asm__ volatile("dsb\n isb");
}
#else
static __attribute__((naked, aligned(4))) void trap(void) { __asm__ volatile("la sp, __stack_top\n csrr a0, mcause\n j crashed\n"); }
static void trap_init(void) { __asm__ volatile("csrw mtvec, %0" :: "r"(trap)); }
#endif

/* The same task without redundancy, for comparison. */
static void alone(int kind) {
    xd_core_t *me = XD_SELF; xc_ctx_t *t = XD_CTX;
    me->t_start = XD_NOW(); xd_spawn(kind, xc_buf_len(kind)); xc_run(t);
    me->out = t->result; me->t_end = XD_NOW(); xisa_fence(); me->fin = XD_FIN_SOLO;
}
/* Called by the startup code before anything else. */
__attribute__((used)) void early(void) {
#ifndef XD_AUDIT
    xd_protect();
#endif
}
int main(void) {
    xd_t *g = XD_G;
    trap_init(); xd_open(2, 1);
    g->img[XD_ME].tab = (uint32_t)xc_fn_table; g->img[XD_ME].nfn = XD_NFN; g->img[XD_ME].lo = (uint32_t)__xc_text_start; g->img[XD_ME].hi = (uint32_t)__xc_text_end; g->img[XD_ME].trap = (uint32_t)trap & ~1u;
    xisa_fence(); xd_open(2, 0);
    while (g->magic != XD_MAGIC) { }
    xd_config();
    if (xd_cfg.mode == XD_M_DMR) xd_run(); else if (xd_cfg.alone == XD_ME) alone((int)xd_cfg.kind);
    for (;;) { }
}

/* RISC-V image: runs whatever tasks it owns. */
#include "xworker.h"
int main(void) {
    xc_shared_t *x = XCS;
    while (x->magic != XISA_MAGIC) { }
    xisa_fence(); x->rv_ready = 1;
    while (!x->stop) {
        if (x->policy == 9) { xs_worker(); xisa_fence(); x->rv_ready = 2; while (!x->stop) { } break; }
        uint32_t n = x->ntask;
        for (uint32_t k = 0; k < n; k++) if (xc_acquire(&x->t[k], 1)) xc_slice(&x->t[k], 1, x->policy);
    }
    return 0;
}

/* Host reference: runs the exact task code (shared/xrt.c) on the host CPU
 * (x86-64 SSE, IEEE-754 single precision) to give ground-truth results for
 * the cross-ISA migration tests. The shared window is mapped at its real
 * physical address so the same fixed-address macros work unchanged. */
#include <stdio.h>
#include <sys/mman.h>
#include "../shared/xrt.h"
int main(void) {
    void *p = mmap((void *)XISA_SHARED_BASE, 0x22000, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (p != (void *)XISA_SHARED_BASE) { perror("mmap"); return 1; }
    const uint32_t kinds[3] = { TK_CRC, TK_FIR, TK_MIX };
    const char *names[3] = { "CRC32", "FIR-f32", "MIX" };
    xrt_fill_inputs();
    for (int i = 0; i < 3; i++) {
        xtask_t *t = &XRT->task[i];
        xrt_task_init(t, kinds[i], 0);
        while (!xrt_task_step(t)) { }
        printf("%-8s 0x%08x\n", names[i], t->result);
    }
    return 0;
}

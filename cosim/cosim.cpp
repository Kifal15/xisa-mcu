// Lock-step co-simulation of any two RP2350 cores over one shared SRAM:
//   am  Cortex-M33 + Hazard3      aa  two Cortex-M33      rr  two Hazard3
// Cortex-M33: picoem timing model. Hazard3: RTL in its RP2350 configuration.
//
// Every global cycle advances both cores by one cycle and resolves SRAM bank
// conflicts. SRAM is the picoem memory array, so a store by either core is
// visible to the other from the next cycle.
// Bank model (--banks): SRAM0-3 word-striped at 0x20000000, SRAM4-7 at
// 0x20040000, SRAM8/9 above 0x20080000; one access per bank per cycle, rotating
// priority; a loser waits one cycle. A Hazard3 has a fetch port and a data port.
// The accesses of an M33 instruction are spread over its cycles.
#include "Vtb.h"
#include "verilated.h"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <memory>
#include <vector>
struct Xm;
extern "C" {
Xm *xm_new(); void xm_load(Xm *, uint32_t, const uint8_t *, size_t); void xm_start(Xm *, uint32_t, uint32_t);
void xm_cycle(Xm *); uint32_t xm_access(Xm *, uint32_t, uint32_t *, uint32_t *); void xm_stall(Xm *, uint32_t, uint32_t);
uint32_t xm_read32(Xm *, uint32_t); void xm_write8(Xm *, uint32_t, uint8_t); void xm_write32(Xm *, uint32_t, uint32_t); uint32_t xm_pc(Xm *, uint32_t);
}
static const uint32_t TIMER = 0x20081ff0u, DONE = 0x20081ff4u, PUTC = 0x20081ff8u;
static inline int bank(uint32_t a) {
    if (a >> 28 != 2) return -1;
    uint32_t o = a & 0xFFFFFF;
    if (o < 0x40000) return (o >> 2) & 3;
    if (o < 0x80000) return 4 + ((o >> 2) & 3);
    return o < 0x81000 ? 8 : 9;
}
static std::vector<uint8_t> load(const char *p) { std::ifstream f(p, std::ios::binary); if (!f) { perror(p); exit(1); } return {std::istreambuf_iterator<char>(f), {}}; }

struct Port { bool vld = false, write = false; uint32_t addr = 0; int size = 0; };
struct Rv {                                   // one Hazard3
    VerilatedContext ctx; Vtb top{&ctx}; Port I, D; uint32_t stub[2]; bool err = false;
    explicit Rv(uint32_t entry) {
        stub[0] = 0x000002b7u | ((entry + 0x800) & 0xFFFFF000u); stub[1] = 0x00028067u | ((entry & 0xFFFu) << 20);    // lui t0; jalr x0, lo(t0)
        top.i_hready = top.d_hready = 1; top.eval(); top.clk = 1; top.tck = 1; top.eval(); top.clk = 0; top.tck = 0; top.trst_n = 1; top.rst_n = 1; top.eval();
        top.i_hexokay = top.d_hexokay = 1;
    }
    void edge() { top.clk = 0; top.eval(); top.clk = 1; top.eval(); }
    template <class R> void port(Xm *m, Port &p, bool hold, R &hready, uint32_t &hrdata, uint32_t hwdata, uint32_t htrans, bool hwrite, uint32_t haddr, uint32_t hsize) {
        hready = !hold; if (hold) return;
        if (p.vld) {
            if (p.write) for (int k = 0; k < (1 << p.size); k++) xm_write8(m, p.addr + k, hwdata >> (8 * ((p.addr + k) & 3)));
            else if (p.addr >= 0x80000040u && p.addr < 0x80000048u) hrdata = stub[(p.addr >> 2) & 1];
            else if (p.addr >> 28 == 2) hrdata = xm_read32(m, p.addr);
            else if (p.addr >> 28 == 8) hrdata = 0;
            else { fprintf(stderr, "Hazard3 bad address %08x\n", p.addr); err = true; }
        }
        p.vld = htrans >> 1; p.write = hwrite; p.addr = haddr; p.size = hsize;
    }
    // Complete the data phases latched last cycle and latch the new address phases.
    void serve(Xm *m, bool ihold, bool dhold) {
        port(m, I, ihold, top.i_hready, top.i_hrdata, top.i_hwdata, top.i_htrans, top.i_hwrite, top.i_haddr, top.i_hsize);
        port(m, D, dhold, top.d_hready, top.d_hrdata, top.d_hwdata, top.d_htrans, top.d_hwrite, top.d_haddr, top.d_hsize);
    }
};

int main(int argc, char **argv) {
    if (argc < 6) { fprintf(stderr, "usage: cosim am|aa|rr image0.bin image1.bin image1_address max_cycles [--banks]\n"); return 1; }
    const char *pair = argv[1]; auto i0 = load(argv[2]), i1 = load(argv[3]); uint32_t base[2] = { 0x20000000u, (uint32_t)strtoul(argv[4], 0, 0) }; uint64_t maxc = strtoull(argv[5], 0, 0);
    bool banks = argc > 6 && !strcmp(argv[6], "--banks");
    Xm *m = xm_new(); xm_load(m, base[0], i0.data(), i0.size()); xm_load(m, base[1], i1.data(), i1.size());
    std::unique_ptr<Rv> rv[2]; bool arm[2]; int sched[2][64]; for (auto &s : sched) for (int &x : s) x = -1;     // M33 bank use in upcoming cycles
    for (int k = 0; k < 2; k++) { arm[k] = pair[k == 0 ? 0 : 1] == 'a' && !(k == 1 && !strcmp(pair, "am")); if (arm[k]) xm_start(m, k, base[k]); else rv[k] = std::make_unique<Rv>(base[k]); }
    bool any_arm = arm[0] || arm[1]; uint64_t c = 0, stall[2] = {0, 0}; unsigned rr = 0; bool err = false;
    for (; c < maxc; c++) {
        xm_write32(m, TIMER, (uint32_t)c);
        for (uint32_t k = 0; k < 2; k++) {                  // per-core alarm: {time, address}
            uint32_t A = TIMER - 16 + 8 * k, f = xm_read32(m, A + 4);
            if (f && (int32_t)((uint32_t)c - xm_read32(m, A)) >= 0) { xm_write32(m, f, 1); xm_write32(m, A + 4, 0); }
        }
        if (any_arm) xm_cycle(m);
        for (int k = 0; k < 2; k++) if (!arm[k]) rv[k]->edge();
        bool hold[4] = {false, false, false, false};         // [core * 2 + {fetch or M33, data}]
        if (banks) {
            int want[4] = {-1, -1, -1, -1};
            for (int k = 0; k < 2; k++) {
                if (arm[k]) {
                    uint32_t acc[20], cost, n = xm_access(m, k, acc, &cost);
                    for (uint32_t j = 0; j < n; j++) sched[k][(c + (j < cost ? j : cost - 1)) & 63] = bank(acc[j]);
                    want[2 * k] = sched[k][c & 63]; sched[k][c & 63] = -1;
                } else { want[2 * k] = rv[k]->I.vld ? bank(rv[k]->I.addr) : -1; want[2 * k + 1] = rv[k]->D.vld ? bank(rv[k]->D.addr) : -1; }
            }
            for (int a = 0; a < 4; a++) for (int b = a + 1; b < 4; b++)
                if (want[a] >= 0 && want[a] == want[b] && !hold[a] && !hold[b]) hold[rr++ & 1 ? a : b] = true;
            for (int k = 0; k < 2; k++) { stall[k] += hold[2 * k] + hold[2 * k + 1]; if (arm[k] && hold[2 * k]) xm_stall(m, k, 1); }
        }
        for (int k = 0; k < 2; k++) if (!arm[k]) { rv[k]->serve(m, hold[2 * k], hold[2 * k + 1]); err |= rv[k]->err; }
        uint32_t ch = xm_read32(m, PUTC); if (ch) { fputc(ch & 0xFF, stdout); xm_write32(m, PUTC, 0); }
        if (err || xm_read32(m, DONE) == 0x444F4E45u) break;
    }
    fflush(stdout);
    fprintf(stderr, "cosim %s: %llu cycles, stalls core0 %llu, core1 %llu%s\n", pair, (unsigned long long)c, (unsigned long long)stall[0], (unsigned long long)stall[1], c >= maxc ? "  TIMEOUT" : "");
    if (c >= maxc) for (int k = 0; k < 2; k++) if (arm[k]) fprintf(stderr, "core%d pc %08x\n", k, xm_pc(m, k));
    return c >= maxc || err;
}
double sc_time_stamp() { return 0; }

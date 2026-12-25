// Fault injection for redundant execution (coro/xdmr.h, cosim/dmr.c).
//
//   xcosim am|aa|rr img0 img1 0x20060000 max_cycles --banks --dmr key=value ...
//
// Without --dmr nothing here is active and the simulator behaves as before.
// Firmware configuration: mode kind interval retry run0 run1 sync flags alone
//   exp=none   one fault-free run
//   exp=sram   one bit of one live word (context, used arena, buffer) of one replica
//   exp=load   one bit of the value returned by the next SRAM load of one core
//   exp=reg    one bit of r0-r12, sp or lr of a Cortex-M33
//   exp=kill   one core stops for good      exp=trap  one core takes a fault
//   exp=mut    one bit of one executed instruction of the task code, in every
//              Cortex-M33 image from the start (scope=runtime: of the checker instead)
//              replay=FILE,PREFIX: the mutations recorded in the log lines with this prefix
//   exp=dec    a decoder error in every Cortex-M33: one bit is misread in every instruction of
//              one kind (ops=FILE from opclass.py), runtime included; scope=word: only in
//              instructions with one particular encoding. Kinds are drawn from those the task executes.
//   exp=nop    as dec, but the instructions of the kind have no effect at all; experiment i takes the
//              i-th kind that the task executes, so that n = their number covers all
//   exp=vsel   the VSEL decoding error of picoem 0.2.6 in every Cortex-M33
// n=N seed=S: N experiments; out=FILE: append one line each, skip those already
// there; core=K: only this core. A fault-free run comes first and supplies the
// duration and the expected output. The parent process then replays the run and
// forks a child at every injection time, so the common prefix is simulated once.
#pragma once
#include "../coro/xdmr_layout.h"
#include <algorithm>
#include <cstddef>
#include <set>
#include <string>
#include <map>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
extern "C" { void xm_flip_reg(Xm *, uint32_t, uint32_t, uint32_t); void xm_flip_load(Xm *, uint32_t, uint32_t); uint32_t xm_flip_hit(Xm *, uint32_t); void xm_halt(Xm *, uint32_t); void xm_set_pc(Xm *, uint32_t, uint32_t); }
#define XG(f) (XD_G_ADDR + (uint32_t)offsetof(xd_t, f))
#define XC(k, f) (XD_C_ADDR(k) + (uint32_t)offsetof(xd_core_t, f))

struct RvFault { bool dead = false; uint32_t flip = 0, hit = 0, badfetch = 0; };       // per Hazard3
struct Inj {
    struct Rng { uint64_t s; uint32_t u() { uint64_t z = (s += 0x9E3779B97F4A7C15ull); z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull; z = (z ^ (z >> 27)) * 0x94D049BB133111EBull; return (uint32_t)((z ^ (z >> 31)) >> 16); } uint32_t below(uint32_t n) { return (uint32_t)(((uint64_t)u() * n) >> 32); } };
    struct Gold { uint32_t ok, t0, t1, out, buf[XD_BUF_SZ / 4]; uint8_t seen[0x8000]; };
    struct Shot { int id; uint64_t t; uint32_t core, a, b, c; };
    bool on = false; Xm *m = nullptr; bool arm[2]; RvFault *rf[2] = {nullptr, nullptr}; std::map<std::string, std::string> o; std::string exp, pair;
    Gold *g = nullptr; std::vector<Shot> shots; size_t next = 0; Shot cur{-1, 0, 0, 0, 0, 0}; uint64_t t_inj = 0, maxc = 0; bool child = false, golden = false, cover = false; char what[160] = "-"; uint32_t buflen = 0;
    uint32_t mode = 0, kind = 0, interval = 0, which = 0, flags = 0;       // the configuration as given: a fault may overwrite the copy in simulated memory

    uint32_t num(const char *k, uint32_t d) { auto i = o.find(k); return i == o.end() ? d : (uint32_t)strtoul(i->second.c_str(), 0, 0); }
    uint32_t rd(uint32_t a) { return xm_read32(m, a); }
#define CF(k, f) rd(XC(k, f))
    void setup(int argc, char **argv, int first, Xm *mm, const char *p) {
        on = true; m = mm; pair = p;
        for (int i = first; i < argc; i++) { std::string s = argv[i]; size_t e = s.find('='); if (e != s.npos) o[s.substr(0, e)] = s.substr(e + 1); }
        exp = o.count("exp") ? o["exp"] : "none";
        for (uint32_t a = XISA_SHARED_BASE; a < XISA_SHARED_BASE + 0x1A000; a += 4) xm_write32(m, a, 0);
        struct { const char *k; uint32_t a, d; } cfg[] = { {"mode", XG(mode), 0}, {"kind", XG(kind), 0}, {"interval", XG(interval), 1}, {"retry", XG(retry_max), 3}, {"run0", XG(run_max[0]), 0x7FFFFFFF}, {"run1", XG(run_max[1]), 0x7FFFFFFF}, {"sync", XG(wait_sync), 60000}, {"flags", XG(flags), 0}, {"alone", XG(alone), 0}, {"protect", XG(protect), num("mode", 0) == XD_M_ALONE ? 0 : ~0u} };
        for (auto &c : cfg) xm_write32(m, c.a, num(c.k, c.d));
        xm_write32(m, XG(magic), XD_MAGIC); buflen = num("buf", 0);
        mode = num("mode", 0); kind = num("kind", 0); interval = num("interval", 1); which = num("alone", 0); flags = num("flags", 0);
        g = (Gold *)mmap(nullptr, sizeof(Gold), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    }
    std::string tag() { char b[128]; snprintf(b, sizeof b, "%s,%s%s,k%u,i%u", exp.c_str(), pair.c_str(), mode == XD_M_ALONE ? (which ? "-alone1" : "-alone0") : "", kind, interval); return b; }
    struct Op { uint32_t core, off, size; std::string word, kind; }; std::vector<Op> ops; std::vector<std::string> kinds;      // kinds: of image 0, sorted
    const std::string &key(const Op &p) { return o["scope"] == "word" ? p.word : p.kind; }
    void load_ops() { std::ifstream f(o["ops"]); Op p; while (f >> p.core >> std::hex >> p.off >> std::dec >> p.size >> p.word >> p.kind) ops.push_back(p); std::set<std::string> s; for (auto &q : ops) if (!q.core) s.insert(key(q)); kinds.assign(s.begin(), s.end()); }
    bool chance(uint32_t k) { return !o.count("core") || num("core", 0) == k; }

    std::vector<std::pair<uint32_t, uint32_t>> code_ranges() {      // task functions, or the checker and its main loop
        std::vector<std::pair<uint32_t, uint32_t>> v; std::ifstream f(o["syms"]); std::string l; bool rt = o["scope"] == "runtime";
        while (std::getline(f, l)) { unsigned a, n; char t, s[256]; if (sscanf(l.c_str(), "%x %x %c %255s", &a, &n, &t, s) != 4) continue;
            bool task = !strncmp(s, "_ZL", 3), run = !strncmp(s, "xd_", 3) || !strcmp(s, "main") || !strcmp(s, "xc_run_until"); if (rt ? run : task) v.push_back({a & 0xFFFFF, n}); }
        return v;
    }
    void plan() {                               // draw all experiments; the time comes first so that it does not depend on the kind
        int n = (int)num("n", 0); uint32_t seed = num("seed", 1), span = g->t1 - g->t0; std::set<int> have;
        if (o.count("out")) { std::ifstream f(o["out"]); std::string l, p = tag() + ","; while (std::getline(f, l)) if (!l.compare(0, p.size(), p)) have.insert(atoi(l.c_str() + p.size())); }
        std::vector<uint32_t> pcs;
        if (exp == "mut") for (auto &r : code_ranges()) for (uint32_t a = r.first; a < r.first + r.second; a += 2) if (a / 2 < sizeof g->seen && g->seen[a / 2]) pcs.push_back(a);
        std::vector<uint32_t> ks;                                   // dec: the kinds that the task executes
        if (exp == "dec" || exp == "nop") { load_ops(); std::set<uint32_t> u; auto rs = code_ranges(); for (auto &p : ops) if (!p.core && p.off / 2 < sizeof g->seen && g->seen[p.off / 2]) for (auto &r : rs) if (p.off >= r.first && p.off < r.first + r.second) u.insert((uint32_t)(std::lower_bound(kinds.begin(), kinds.end(), key(p)) - kinds.begin())); ks.assign(u.begin(), u.end()); if (o.count("count")) fprintf(stderr, "%zu kinds\n", ks.size()); }
        if (exp == "vsel") n = 1;
        std::map<int, std::pair<uint32_t, uint32_t>> same_as;        // replay=FILE,PREFIX: the mutations of an earlier campaign, by id
        if (o.count("replay")) { size_t q = o["replay"].find(','); std::ifstream f(o["replay"].substr(0, q)); std::string l, p = o["replay"].substr(q + 1) + ","; while (std::getline(f, l)) if (!l.compare(0, p.size(), p)) { unsigned a, b; const char *w = strstr(l.c_str(), exp == "dec" || exp == "nop" ? ",dc" : ",pc"); if (w && sscanf(w + 3, "%x.%u", &a, &b) == 2) same_as[atoi(l.c_str() + p.size())] = {a, b}; } }
        for (int i = 0; i < n; i++) {
            Rng r{((uint64_t)seed << 32) ^ (uint64_t)i * 0x1000193u}; Shot s{i, 0, 0, 0, 0, 0};
            s.t = g->t0 + r.below(span); s.core = r.below(2); s.a = r.u(); s.b = r.below(32); s.c = r.u();
            if (mode == XD_M_ALONE) s.core = which;
            if (o.count("core")) s.core = num("core", 0);
            if (exp == "reg" && !arm[s.core]) s.core ^= 1;
            if (exp == "mut") { if (pcs.empty()) { fprintf(stderr, "no code covered\n"); exit(1); } s.t = 0; s.a = pcs[r.below((uint32_t)pcs.size())]; if (o.count("replay")) { if (!same_as.count(i)) { fprintf(stderr, "replay: id %d missing\n", i); exit(1); } s.a = same_as[i].first; s.c = same_as[i].second; } }
            if (exp == "dec" || exp == "nop") { if (ks.empty()) { fprintf(stderr, "no kinds covered\n"); exit(1); } s.t = 0; if (exp == "nop" && !o.count("replay") && i >= (int)ks.size()) { fprintf(stderr, "only %zu kinds\n", ks.size()); exit(1); } s.a = ks[(exp == "nop" ? (uint32_t)i : r.below((uint32_t)ks.size())) % ks.size()]; if (o.count("replay")) { if (!same_as.count(i)) { fprintf(stderr, "replay: id %d missing\n", i); exit(1); } s.a = same_as[i].first; s.c = same_as[i].second; } }
            if (exp == "vsel") s.t = 0;
            if (!have.count(i)) shots.push_back(s);
        }
        std::stable_sort(shots.begin(), shots.end(), [](const Shot &a, const Shot &b) { return a.t < b.t; });
    }
    void fire(uint64_t c) {
        t_inj = c; uint32_t k = cur.core, bit = cur.b;
        if (exp == "sram") {
            uint32_t R = XD_R_ADDR(k), used = rd(R + 16) - R; if (used < XD_ARENA_OFF || used > XD_ARENA_OFF + XD_ARENA_SZ) used = XD_ARENA_OFF;     // 16: Ctx::sp
            uint32_t w = (uint32_t)(((uint64_t)cur.a * ((used + buflen) / 4)) >> 32) * 4, a = R + (w < used ? w : XD_BUF_OFF + w - used);
            xm_write32(m, a, rd(a) ^ (1u << bit)); snprintf(what, sizeof what, "%s+%x.%u", w < XD_ARENA_OFF ? "ctx" : w < used ? "arena" : "buf", a - R, bit);
        } else if (exp == "load") { if (arm[k]) xm_flip_load(m, k, bit); else rf[k]->flip = 1 + bit; snprintf(what, sizeof what, "bit%u", bit); }
        else if (exp == "reg") { uint32_t r = cur.a % 15; xm_flip_reg(m, k, r, bit); snprintf(what, sizeof what, "r%u.%u", r, bit); }
        else if (exp == "kill") { if (arm[k]) xm_halt(m, k); else rf[k]->dead = true; }
        else if (exp == "trap") { if (arm[k]) xm_set_pc(m, k, 0x30000000u); else rf[k]->badfetch = rd(XG(img[0].trap) + k * (uint32_t)sizeof(((xd_t *)0)->img[0])); }
        else if (exp == "mut") {
            uint32_t at = 0x20000000u + cur.a, w0 = rd(at) >> (8 * (at & 2)) & 0xFFFF, b = cur.c % ((w0 >> 11) >= 0x1D ? 32 : 16); uint32_t h = at + (b >= 16 ? 2 : 0);
            for (int q = 0; q < 2; q++) if (arm[q]) { uint32_t p = h + (q ? 0x60000u : 0); xm_write8(m, p + (b >> 3 & 1), (uint8_t)(rd(p) >> (8 * (p & 3)) >> (b & 8) ^ (1u << (b & 7)))); }
            snprintf(what, sizeof what, "pc%x.%u", cur.a, b);
        } else if (exp == "dec" || exp == "nop") {
            uint32_t b = 0, n[2] = {0, 0};
            for (auto &p : ops) if (key(p) == kinds[cur.a]) {
                b = cur.c % (p.size * 8); if (!arm[p.core]) continue;
                uint32_t h = 0x20000000u + (p.core ? 0x60000u : 0) + p.off + (b >= 16 ? 2 : 0); n[p.core]++;
                if (exp == "nop") { h -= b >= 16 ? 2 : 0; for (uint32_t z = 0; z < p.size; z += 2) { xm_write8(m, h + z, 0x00); xm_write8(m, h + z + 1, 0xBF); } continue; }
                xm_write8(m, h + (b >> 3 & 1), (uint8_t)(rd(h) >> (8 * (h & 3)) >> (b & 8) ^ (1u << (b & 7))));
            }
            std::string k = kinds[cur.a]; std::replace(k.begin(), k.end(), ',', ' ');
            snprintf(what, sizeof what, "dc%x.%u:%s:%u/%u", cur.a, exp == "nop" ? 99 : b, k.c_str(), n[0], n[1]);
        } else if (exp == "vsel") setenv("PICOEM_OLD_VSEL", "1", 1);
    }
    int spawn() { fflush(stdout); fflush(stderr); pid_t p = fork(); if (p == 0) child = true; return p; }
    int reap(pid_t p) { int st = 0; waitpid(p, &st, 0); return st; }
    void emit(const std::string &s) { if (o.count("out")) { FILE *f = fopen(o["out"].c_str(), "a"); fputs(s.c_str(), f); fclose(f); } else { fputs(s.c_str(), stdout); fflush(stdout); } }

    // Start of every cycle. Returns true when this process has nothing more to do.
    bool tick(uint64_t c) {
        if (child) return false;
        if (c == 0) {
            unsetenv("PICOEM_OLD_VSEL");
            pid_t p = spawn(); if (child) { golden = true; cover = exp == "mut" || exp == "dec" || exp == "nop"; maxc = 400000000; return false; }
            reap(p); if (exp == "none") return true;
            if (!g->ok) { emit(tag() + ",-1,FAULT-FREE RUN FAILED\n"); return true; }
            plan();
        }
        while (next < shots.size() && shots[next].t <= c) {
            cur = shots[next]; pid_t p = spawn();
            if (child && getenv("XD_DIFF")) for (uint32_t a = 0x20000000u; a < 0x20080000u; a += 4) snap.push_back(rd(a));      // XD_DIFF=1: list what was overwritten outside the memory of the task
            if (child) { maxc = c + (uint64_t)(g->t1 - g->t0) * num("tmul", 6) + num("tadd", 400000); fire(c); return false; }
            int st = reap(p); if (st) emit(tag() + "," + std::to_string(cur.id) + ",SIMULATOR-ABORT," + std::to_string(st) + "\n");
            next++;
        }
        return next >= shots.size();
    }
    void see(uint32_t pc) { if (pc - 0x20000000u < 0x10000u) g->seen[(pc & 0xFFFF) / 2] = 1; }
    bool same(int k) { for (uint32_t i = 0; i < buflen; i += 4) if (rd(XD_R_ADDR(k) + XD_BUF_OFF + i) != g->buf[i / 4]) return false; return CF(k, out) == g->out; }
    bool copies() { for (uint32_t i = 0; i < buflen; i += 4) if (rd(XD_R_ADDR(0) + XD_BUF_OFF + i) != rd(XD_R_ADDR(1) + XD_BUF_OFF + i)) return false; return CF(0, out) == CF(1, out); }

    // The consumer's view after a redundant run: the final checkpoint, if both cores have signed it and it matches its checksums.
    bool from_checkpoint(bool &good) {
        for (int q = 0; q < 2; q++) {
            uint32_t K = XD_K_ADDR(q), used = rd(K + 4), sum[2]; xd_hdr_t h[2]; for (int i = 0; i < 16; i++) ((uint32_t *)h)[i] = rd(K + 4 * i);
            bool ok = h[0].end == 1 && h[1].end == 1 && h[0].epoch == h[1].epoch && h[1].used == used && h[0].buflen == buflen && h[1].buflen == buflen && used >= XD_ARENA_OFF && used <= XD_BUF_OFF;
            for (int k = 0; k < 2; k++) ok = ok && h[k].chk == ~(h[k].epoch * 3u + h[k].used * 5u + h[k].buflen * 7u + h[k].sum + h[k].other * 9u + (h[k].end << 30));
            ok = ok && h[0].other == h[1].sum && h[1].other == h[0].sum;
            if (!ok) continue;
            uint32_t n1 = (used + XD_BLK - 1) / XD_BLK, n = n1 + (buflen + XD_BLK - 1) / XD_BLK, M = K + (uint32_t)offsetof(xd_slot_t, map), T = K + (uint32_t)offsetof(xd_slot_t, data); sum[0] = sum[1] = h[0].epoch;
            auto mix = [](uint32_t a, uint32_t w) { return (a << 1 | a >> 31) ^ w; };
            for (uint32_t b = 0; b < n; b++) {
                uint32_t &s = sum[b >= n / 2], p = b < n1 ? b * XD_BLK : XD_BUF_OFF + (b - n1) * XD_BLK, e = std::min(p + XD_BLK, b < n1 ? used : XD_BUF_OFF + buflen), mp = M + p / XD_BLK * 4;
                for (; p < e; p += 4) s = mix(s, rd(T + p));
                s = mix(s, rd(mp));
            }
            if (sum[0] != h[0].sum || sum[1] != h[1].sum) continue;
            good = rd(T + 52) == g->out; for (uint32_t i = 0; i < buflen; i += 4) good = good && rd(T + XD_BUF_OFF + i) == g->buf[i / 4];          // 52: Ctx::result
            return true;
        }
        return false;
    }
    std::vector<uint32_t> snap; uint64_t t_fin = 0;

    // End of a child's run? Classify and report.
    bool done(uint64_t c) {
        if (!child || ((c & 15) && c < maxc)) return false;
        uint32_t fin[2] = { CF(0, fin), CF(1, fin) }, crash[2] = { CF(0, crash), CF(1, crash) }, solo = rd(XG(solo)); bool gone[2]; int rel = -1; const char *cls = nullptr;
        for (int k = 0; k < 2; k++) gone[k] = crash[k] || fin[k] == XD_FIN_STOP || (cur.id >= 0 && exp == "kill" && (int)cur.core == k) || (solo && solo != 1u + k && fin[k] != XD_FIN_OK) || (fin[k] == XD_FIN_OK && solo == 2u - k);
        bool alone = mode == XD_M_ALONE; uint32_t a = which;
        if (alone) { if (fin[a] == XD_FIN_SOLO) rel = (int)a; else if (crash[a]) cls = "CRASH"; }
        else if (fin[0] == XD_FIN_OK && fin[1] == XD_FIN_OK) rel = 2;
        else {
            for (int k = 0; k < 2; k++) {
                bool good, late; if (fin[k] == XD_FIN_OK && !t_fin) t_fin = c;
                late = t_fin && c - t_fin > 3000;
                if (fin[k] == XD_FIN_OK && (gone[1 - k] || late)) {                             // the other core never reported ...
                    if (from_checkpoint(good)) rel = k; else if (gone[1 - k]) cls = "NO-VALID-COPY";   // ... but it signed the final checkpoint
                }
            }
            for (int k = 0; k < 2 && rel < 0 && !t_fin; k++) if (fin[k] == XD_FIN_SOLO && solo == 1u + k) {       // the result of a single core counts only if the other one is really gone
                int q = 1 - k; if (crash[q]) rel = k; else if (CF(q, object) || fin[q] == XD_FIN_STOP) cls = "DISPUTED"; else if ((int32_t)((uint32_t)c - CF(q, lease)) > 0) rel = k;
            }
        }
        if (rel < 0 && !cls) { if (!alone && gone[0] && gone[1]) cls = crash[0] && crash[1] ? "BOTH-CRASHED" : "STOPPED"; else if (c >= maxc) cls = "HANG"; else return false; }
        if (golden) {
            int k = rel == 1 ? 1 : 0; g->ok = rel >= 0 && (alone || (copies() && !CF(0, retries) && !CF(1, retries) && !solo));
            g->t0 = alone ? CF(a, t_start) : std::min(CF(0, t_start), CF(1, t_start)); g->t1 = alone ? CF(a, t_end) : std::max(CF(0, t_end), CF(1, t_end));
            g->out = CF(k, out); for (uint32_t i = 0; i < buflen; i += 4) g->buf[i / 4] = rd(XD_R_ADDR(k) + XD_BUF_OFF + i);
            if (o.count("ref") && g->out != num("ref", 0)) g->ok = 0;
            bool good = true; if (!alone && !(flags & XD_F_NOSAVE) && (!from_checkpoint(good) || !good)) g->ok = 0;
            if (exp != "none") return true;
            cls = g->ok ? "OK" : "FALSE-ALARM-OR-WRONG";
        }
        for (size_t i = 0, n = 0; i < snap.size() && n < 20; i++) { uint32_t a = 0x20000000u + 4 * (uint32_t)i; if (((a >= 0x20010000u && a < XISA_SHARED_BASE) || a >= XD_G_ADDR) && rd(a) != snap[i]) { fprintf(stderr, "  changed %x: %x -> %x\n", a, snap[i], rd(a)); n++; } }
        uint32_t det = CF(0, t_detect) | CF(1, t_detect);
        if (golden) { }
        else if (rel >= 0 && !alone && (rel == 2 || fin[rel] == XD_FIN_OK)) { bool good; cls = from_checkpoint(good) ? (good ? (det ? "RECOVERED" : "MASKED") : "SILENT-WRONG") : rel != 2 || !copies() ? "NO-VALID-COPY" : !same(0) ? "SILENT-WRONG" : "RECOVERED"; }
        else if (rel >= 0) cls = !same(rel) ? "SILENT-WRONG" : alone ? "MASKED" : "RECOVERED-ALONE";
        char b[1024]; int n = snprintf(b, sizeof b, "%s,%d,%s,core%u,%s,t=%llu,end=%llu,solo=%u,crash=%x/%x,gold=%u", tag().c_str(), cur.id, cls, cur.core, what, (unsigned long long)t_inj, (unsigned long long)c, solo, crash[0], crash[1], g->t1 - g->t0);
        for (int k = 0; k < 2; k++) n += snprintf(b + n, sizeof b - n, ",c%d:run=%u:wait=%u:cmp=%u:n=%u:words=%u:retry=%u:rs=%u:fb=%u:bad=%x:maxw=%u:maxr=%u:why=%u:det=%u:res=%u:t0=%u:t1=%u", k, CF(k, t_run), CF(k, t_wait), CF(k, t_cmp), CF(k, ncmp), CF(k, words), CF(k, retries), CF(k, resyncs), CF(k, fallbacks), CF(k, bad), CF(k, max_wait), CF(k, max_run), CF(k, reason), CF(k, t_detect), CF(k, t_resume), CF(k, t_start), CF(k, t_end));
        uint32_t hit = exp == "load" ? (arm[cur.core] ? xm_flip_hit(m, cur.core) : rf[cur.core]->hit) : 0; if (hit) n += snprintf(b + n, sizeof b - n, ",hit=%x", hit);
        uint32_t au[3]; for (int i = 0; i < 3; i++) au[i] = CF(0, aud[i]) + CF(1, aud[i]);
        if (au[0] && exp == "none") n += snprintf(b + n, sizeof b - n, ",audit=ptr%u:hdr%u:stale%u", au[0], au[1], au[2]);
        uint32_t nl = exp == "none" ? rd(XG(nlog)) : 0; if (nl) { n += snprintf(b + n, sizeof b - n, ",nlog=%u", nl); for (uint32_t i = 0; i < std::min(nl, 8u); i++) n += snprintf(b + n, sizeof b - n, ";%x:%x/%x", rd(XG(log[3 * i])), rd(XG(log[3 * i + 1])), rd(XG(log[3 * i + 2]))); }
        emit(std::string(b) + "\n"); return true;
    }
};
static Inj inj;

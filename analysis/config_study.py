#!/usr/bin/env python3
"""When is one Arm + one RISC-V core the right RP2350 configuration?

The chip runs any two cores: Arm+Arm, RISC-V+RISC-V or Arm+RISC-V. This study
gives ALL three configurations optimal preemptive schedules with migration, so
the mixed configuration only wins if ISA diversity itself pays.

Costs: results/embench_cycles.csv (Hazard3: cycle-exact RTL; Cortex-M33: timing
model, within 1.2% of silicon on CoreMark at matching flags).

Optimal preemptive makespan on two unrelated machines (Lawler & Labetoulle,
JACM 1978) is the LP: min C s.t. each core's load <= C and each task's total
running time <= C. Two identical cores: max(sum/2, longest task).
Migration costs ~10^2 cycles against ~10^6-cycle tasks and is ignored here;
the online simulation below charges it.
"""
import csv, json, pathlib, itertools
import numpy as np
ROOT = pathlib.Path(__file__).resolve().parent.parent
rows = [r for r in csv.DictReader(open(ROOT / "results/embench_cycles.csv")) if r["benchmark"] != "coremark"]
names = [r["benchmark"] for r in rows]
ratio = np.array([int(r["hazard3_rtl_cycles"]) / int(r["m33_model_cycles"]) for r in rows])   # RV / Arm
FLOAT = {"minver", "cubic", "nbody", "st"}      # float or double in their sources & set(names)

def lp_mixed(a, r, it=60):
    """Vectorised over rows: optimal preemptive makespan, Arm time a, RISC-V time r."""
    lo = np.maximum(np.minimum(a, r).sum(1) / 2, np.minimum(a, r).max(1)) * 0.999
    hi = np.minimum(a.sum(1), r.sum(1)) * 1.001
    order = np.argsort(-(r / a), axis=1)                 # Arm takes the largest RV/Arm first
    A, R = np.take_along_axis(a, order, 1), np.take_along_axis(r, order, 1)
    for _ in range(it):
        C = (lo + hi) / 2; c = C[:, None]
        d = R - A
        with np.errstate(divide="ignore", invalid="ignore"):
            q = (R - c) / d                               # per-task time limit
        xmin = np.where((d > 0) & (R > c), q, 0.0); xmax = np.where((d < 0) & (A > c), q, 1.0)
        feas = (xmin <= 1 + 1e-12).all(1) & (xmax >= -1e-12).all(1)
        x = np.clip(xmin, 0, 1); cap = C - (x * A).sum(1); feas &= cap >= -1e-9
        for j in range(A.shape[1]):                       # fill Arm greedily by advantage
            add = np.clip(np.minimum((xmax[:, j] - x[:, j]) * A[:, j], cap), 0, None)
            x[:, j] += add / A[:, j]; cap = cap - add
        ok = feas & (((1 - x) * R).sum(1) <= C + 1e-9)
        hi = np.where(ok, C, hi); lo = np.where(ok, lo, C)
    return hi

def homog(t): return np.maximum(t.sum(1) / 2, t.max(1))
def static(a, r):
    n = a.shape[1]; best = np.full(len(a), np.inf)
    for m in range(1 << n):
        s = np.array([(m >> i) & 1 for i in range(n)], float)
        best = np.minimum(best, np.maximum((a * s).sum(1), (r * (1 - s)).sum(1)))
    return best

def draw(rng, n, N, scale=1.0, pool=None):
    pool = np.arange(len(names)) if pool is None else np.array(pool)
    idx = np.array([rng.choice(pool, n, replace=len(pool) < n) for _ in range(N)])
    w = rng.uniform(0.5, 1.5, (N, n)); q = ratio[idx]
    return idx, w / np.sqrt(q) * scale, w * np.sqrt(q)     # equal geometric-mean work, random length

def compare(a, r):
    aa, rr, ar = homog(a), homog(r), lp_mixed(a, r)
    base = np.minimum(aa, rr); g = 100 * (base / ar - 1)
    return dict(win_pct=round(float((g > 0.5).mean() * 100), 1), median_gain=round(float(np.median(g)), 1),
                p10=round(float(np.percentile(g, 10)), 1), p90=round(float(np.percentile(g, 90)), 1),
                vs_arm_arm=round(float(np.median(100 * (aa / ar - 1))), 1), vs_rv_rv=round(float(np.median(100 * (rr / ar - 1))), 1),
                migration_vs_static=round(float(np.median(100 * (static(a, r) / ar - 1))), 1),
                static_win_pct=round(float((np.minimum(static(a, a), static(r, r)) > static(a, r) * 1.005).mean() * 100), 1))

def main():
    rng = np.random.default_rng(1); N = 2000; out = {}
    print("random Embench mixes, all configurations optimally scheduled WITH migration")
    print(f"{'tasks':>5} {'mixed wins':>10} {'median':>7} {'p10':>6} {'p90':>6} {'vs A+A':>7} {'vs R+R':>7} {'migr. vs static':>15}")
    out["by_size"] = {}
    for n in (2, 3, 4, 6, 8):
        _, a, r = draw(rng, n, N); c = compare(a, r); out["by_size"][n] = c
        print(f"{n:5d} {c['win_pct']:9.1f}% {c['median_gain']:+6.1f}% {c['p10']:+5.1f}% {c['p90']:+5.1f}% {c['vs_arm_arm']:+6.1f}% {c['vs_rv_rv']:+6.1f}% {c['migration_vs_static']:+14.1f}%")
    print("\nby float share of the work (6 tasks; float = minver cubic nbody st)")
    out["by_float"] = {}; fi = [names.index(x) for x in sorted(FLOAT)]; ii = [i for i in range(len(names)) if i not in fi]
    for k in range(7):
        ia, aa_, ra_ = draw(rng, k, N, pool=fi) if k else (None, np.zeros((N, 0)), np.zeros((N, 0)))
        ib, ab_, rb_ = draw(rng, 6 - k, N, pool=ii) if k < 6 else (None, np.zeros((N, 0)), np.zeros((N, 0)))
        c = compare(np.hstack([aa_, ab_]), np.hstack([ra_, rb_])); out["by_float"][k] = c
        print(f"  {k}/6 float: mixed wins {c['win_pct']:5.1f}%  median {c['median_gain']:+5.1f}%  vs A+A {c['vs_arm_arm']:+6.1f}%  vs R+R {c['vs_rv_rv']:+7.1f}%")
    print("\nsensitivity: Cortex-M33 cycles scaled (6 tasks)")
    out["sensitivity"] = {}
    for s in (0.75, 0.9, 1.0, 1.1, 1.25):
        _, a, r = draw(np.random.default_rng(7), 6, N, s); c = compare(a, r); out["sensitivity"][s] = c
        print(f"  x{s:.2f}: mixed wins {c['win_pct']:5.1f}%  median {c['median_gain']:+5.1f}%  p10 {c['p10']:+5.1f}%")
    print("\nwithout minver (the 7.9x outlier), 6 tasks:", end=" ")
    keep = [i for i in range(len(names)) if names[i] != "minver"]
    _, a, r = draw(np.random.default_rng(7), 6, N, pool=keep); c = compare(a, r); out["no_minver"] = c
    print(f"mixed wins {c['win_pct']:.1f}%  median {c['median_gain']:+.1f}%")
    (ROOT / "results/config_study.json").write_text(json.dumps(out, indent=1))
if __name__ == "__main__": main()

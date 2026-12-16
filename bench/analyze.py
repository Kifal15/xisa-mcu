#!/usr/bin/env python3
"""Combine raw result files into results/embench_cycles.csv and a summary."""
import csv, pathlib, statistics as st
OUT = pathlib.Path(__file__).resolve().parent / "out"
RES = pathlib.Path(__file__).resolve().parent.parent / "results"; RES.mkdir(exist_ok=True)
def load(n):
    d = {}
    for line in (OUT / f"{n}_results.txt").read_text().split("\n"):
        p = line.split()
        if len(p) == 3 and p[1].isdigit(): d[p[0]] = (int(p[1]), p[2] == "1")
    return d
h3, arm, h3i, pri = load("h3tb"), load("picoem_arm"), load("h3tb_imac"), load("picoem_rv_imac")
rows = []
for b in sorted(h3):
    rows.append(dict(benchmark=b, hazard3_rtl_cycles=h3[b][0], m33_model_cycles=arm[b][0],
        hazard3_rtl_imac_cycles=h3i[b][0], picoem_hazard3_imac_cycles=pri[b][0],
        all_verified=all(x[b][1] for x in (h3, arm, h3i, pri)),
        rv_over_arm=round(h3[b][0] / arm[b][0], 3),
        zb_speedup=round(h3i[b][0] / h3[b][0], 3),
        picoem_rv_error_pct=round(100 * (pri[b][0] - h3i[b][0]) / h3i[b][0], 1)))
with open(RES / "embench_cycles.csv", "w", newline="") as f:
    w = csv.DictWriter(f, fieldnames=list(rows[0])); w.writeheader(); w.writerows(rows)
emb = [r for r in rows if r["benchmark"] != "coremark"]
gm = lambda xs: st.geometric_mean(xs)
print(f"benchmarks: {len(emb)} Embench + CoreMark, all verified: {all(r['all_verified'] for r in rows)}")
print(f"geomean cycles RV/Arm (Embench): {gm([r['rv_over_arm'] for r in emb]):.3f}")
print(f"geomean Zb* speedup (Embench):   {gm([r['zb_speedup'] for r in emb]):.3f}")
errs = [abs(r['picoem_rv_error_pct']) for r in rows]
print(f"picoem Hazard3 timing error vs RTL: mean |err| {st.mean(errs):.1f}%, max {max(errs):.1f}%")
cm = {r['benchmark']: r for r in rows}["coremark"]
print(f"CoreMark/MHz (GCC13, 10 it): Hazard3 RTL {10e6/cm['hazard3_rtl_cycles']:.2f}, M33 model {10e6/cm['m33_model_cycles']:.2f}")
for r in rows: print(f"  {r['benchmark']:15s} RV/Arm {r['rv_over_arm']:.2f}  Zb {r['zb_speedup']:.2f}  picoemErr {r['picoem_rv_error_pct']:+.1f}%")

#!/usr/bin/env python3
"""Online cross-ISA scheduling without a cost model.

Policy "learn-and-meet" (LAM):
  - a task's cycles per safe point are measured on whichever ISA runs it; the
    first quantum on each ISA is how the RV/Arm ratio is learned (migration
    itself is the profiler);
  - at each quantum boundary the Arm core takes the ready task with the largest
    ratio, the RISC-V core the one with the smallest, so both work inwards from
    opposite ends of the ratio order, the shape of the LP optimum;
  - a core never idles while a task is ready; if only one task is left it runs
    on its faster core.
Nothing is told about task length or the timing model. "LAM+" additionally
knows how many safe points each task has left (normal for periodic embedded
jobs) and re-solves the two-core split at each quantum with the learned speeds.
With known=True the speeds come from a recorded progress clock (coro/xsched.h),
so nothing has to be learned by running tasks on the wrong core.
Baselines: round-robin with migration, ISA-blind; affinity-only, no balancing;
best static partition chosen with perfect knowledge.
Migration costs are the measured ones (cycles): Arm->RV 71, RV->Arm 116.
"""
import json, pathlib, numpy as np
import config_study as cs
ROOT = cs.ROOT
MIG = {(0, 1): 71.0, (1, 0): 116.0}
DECIDE = lambda n: float(np.interp(n, [1, 2, 4, 6, 8], [2000, 2723, 3530, 4791, 6072]))   # measured averages, slower core (coro/measure_sched.sh)
CAP = 10                                            # longest run between decisions, in quanta

def split(A, R, it=30):
    """Optimal remaining schedule for a few tasks (scalar LP by bisection).
    Returns (C, x) with x = share of each task's remaining work given to Arm."""
    n = len(A); order = sorted(range(n), key=lambda i: -R[i] / A[i])
    lo, hi, best = 0.0, min(sum(A), sum(R)) * 1.0001, [1.0] * n
    if sum(R) < sum(A): best = [0.0] * n
    for _ in range(it):
        C = (lo + hi) / 2; x = [0.0] * n; xm = [1.0] * n; ok = True
        for i in range(n):
            if R[i] > C:
                if A[i] >= R[i]: ok = False; break
                x[i] = (R[i] - C) / (R[i] - A[i])
                if x[i] > 1: ok = False; break
            if A[i] > C:
                if R[i] >= A[i]: ok = False; break
                xm[i] = (C - R[i]) / (A[i] - R[i])
                if xm[i] < 0: ok = False; break
        if ok:
            cap = C - sum(x[i] * A[i] for i in range(n)); ok = cap >= 0
            for i in order:
                if not ok or cap <= 0: break
                d = min((xm[i] - x[i]) * A[i], cap); x[i] += d / A[i]; cap -= d
            ok = ok and sum((1 - x[i]) * R[i] for i in range(n)) <= C
        if ok: hi, best = C, x
        else: lo = C
    return hi, best

def run(a, r, policy, quantum, step=1e4, noise=0.0, rng=None, adaptive=True, charge=True, known=False):
    """a, r: total cycles per task on Arm / RISC-V. Work is counted in safe
    points; one safe point is `step` cycles on the geometric-mean core."""
    speeds_known = known; n = len(a); pts = np.maximum(1, np.round(np.sqrt(a * r) / step)).astype(int)
    cost = np.stack([a / pts, r / pts], 1); left = pts.copy()
    est = cost.copy() if known else np.full((n, 2), np.nan); last = np.full(n, -1); running = [-1, -1]; t = [0.0, 0.0]
    fin = 0.0; mig = 0; rr = 0; ndec = 0; began = [0.0, 0.0]; took = [0, 0]
    def ratio(i):
        e = est[i]
        return e[1] / e[0] if not np.isnan(e).any() else 1.0
    while (left > 0).any():
        c = 0 if t[0] <= t[1] else 1; now = t[c]; o = 1 - c
        running[c] = -1
        if t[o] <= now: running[o] = -1
        ready = [i for i in range(n) if left[i] > 0 and running[o] != i]
        pick = -1; budget = quantum
        if ready:
            if policy == "rr":
                pick = min(ready, key=lambda i: (i - rr) % n); rr = (pick + 1) % n
            elif policy == "affinity":
                mine = [i for i in ready if (0 if a[i] <= r[i] else 1) == c]; pick = mine[0] if mine else -1
            elif policy == "lam+":                                    # LAM with known remaining safe points
                todo = left.astype(float)                             # the safe-point counter is live: count the unfinished part
                if running[o] >= 0 and t[o] > now: todo[running[o]] += took[o] * (t[o] - now) / (t[o] - began[o])      # of the other core's slice
                live = [i for i in range(n) if todo[i] > 0]
                new = [i for i in ready if np.isnan(est[i, c])]
                if new and len(live) > 1: pick = new[0]
                else:
                    known = [np.nanmean(est[i]) for i in live]
                    A = [todo[i] * (est[i, 0] if est[i, 0] == est[i, 0] else m) for i, m in zip(live, known)]
                    R = [todo[i] * (est[i, 1] if est[i, 1] == est[i, 1] else m) for i, m in zip(live, known)]
                    C, x = split(A, R); best = None; sl = {}
                    for i, Ai, Ri, xi in zip(live, A, R, x):
                        if i not in ready: continue
                        share = xi if c == 0 else 1 - xi
                        if share * (Ai if c == 0 else Ri) < 0.5 * quantum: continue      # plan gives this core nothing of it
                        slack = C - (Ai * xi + Ri * (1 - xi)); sl[i] = slack  # 0: the task must run without pause
                        q = Ri / Ai if c == 0 else Ai / Ri
                        other = (1 - share) * (Ri if c == 0 else Ai)
                        div = other >= 0.5 * quantum                  # divided task: first on Arm, last on RISC-V
                        key = (0, slack) if slack < 2 * quantum else ((1, -1e18 if c == 0 else 1e18) if div else (1, -q))
                        if best is None or key < best[0]: best = (key, i, share * (Ai if c == 0 else Ri) * (1 if div else 1.125))
                    if best:
                        pick = best[1]
                        if adaptive:                                  # run until the plan says otherwise
                            wait = min([v for i, v in sl.items() if i != pick], default=1e18)
                            budget = max(quantum, min(best[2], wait, (40 if speeds_known else CAP) * quantum))
                    elif len(live) > 1:
                        can = [i for i in ready if left[i] * est[i, c] <= C]      # finish by the planned end, or leave it
                        pick = can[0] if can else -1
                    elif not np.isnan(est[ready[0], c]) and (np.isnan(est[ready[0], o]) or est[ready[0], c] <= est[ready[0], o]): pick = ready[0]
            else:                                                     # LAM
                new = [i for i in ready if np.isnan(est[i, c])]       # not yet seen on this ISA
                alone = (left > 0).sum() == 1
                if new and not alone: pick = new[0]
                else:
                    pick = (max if c == 0 else min)(ready, key=ratio)
                    if alone and not np.isnan(est[pick]).any() and (ratio(pick) > 1) == (c == 1): pick = -1
        if pick < 0:                                                  # idle until the other core's boundary
            t[c] = t[o] if t[o] > now else now + quantum
            continue
        k = int(min(left[pick], max(1, round(budget / cost[pick, c]))))
        d = k * cost[pick, c]
        ndec += 1
        if charge and policy.startswith("lam"): d += DECIDE(int((left > 0).sum()))
        if last[pick] >= 0 and last[pick] != c: d += MIG[(last[pick], c)]; mig += 1
        if not speeds_known: est[pick, c] = cost[pick, c] * (1 + (rng.normal(0, noise) if noise else 0))
        left[pick] -= k; last[pick] = c; running[c] = pick; began[c] = now; took[c] = k; t[c] = now + d; fin = max(fin, t[c])
    return fin, mig, ndec

def rr_homog(t, quantum):
    """Two identical cores, unknown task lengths: preemptive round-robin."""
    left = list(t); now = 0.0; k = 0
    while True:
        live = [i for i in range(len(left)) if left[i] > 0]
        if not live: return now
        if len(live) == 1: return now + left[live[0]]
        # fair sharing in fluid form: every live task progresses at rate 2/n (max 1)
        rate = min(1.0, 2.0 / len(live)); d = min(left[i] for i in live) / rate; now += d
        for i in live: left[i] = max(0.0, left[i] - d * rate) if left[i] - d * rate > 1e-6 else 0.0

def main():
    N = 400; W = 4e6; Q = 1e5; out = {}; med = lambda x: float(np.median(x)); rng = np.random.default_rng(11)
    print("A. task lengths UNKNOWN (non-clairvoyant): every configuration online"); out["unknown"] = {}
    print(f"{'tasks':>5} {'LAM vs optimum':>15} {'round-robin':>12} {'affinity':>9}   mixed+LAM vs best homogeneous round-robin")
    mixes = {n: tuple(z * W for z in cs.draw(rng, n, N)[1:]) for n in (3, 4, 6, 8)}
    for n, (a, r) in mixes.items():
        opt = cs.lp_mixed(a, r); f = lambda p: np.array([run(a[i], r[i], p, Q)[0] for i in range(N)])
        lam, rr, af = f("lam"), f("rr"), f("affinity")
        hom = np.array([min(rr_homog(a[i], Q), rr_homog(r[i], Q)) for i in range(N)]); g = 100 * (hom / lam - 1)
        o = dict(lam=med(100 * (lam / opt - 1)), rr=med(100 * (rr / opt - 1)), affinity=med(100 * (af / opt - 1)), wins=float((g > .5).mean() * 100), gain=med(g))
        out["unknown"][n] = {k: round(v, 1) for k, v in o.items()}
        print(f"{n:5d} {o['lam']:+14.1f}% {o['rr']:+11.1f}% {o['affinity']:+8.1f}%   wins {o['wins']:5.1f}%  median {o['gain']:+.1f}%")
    print("\nB. remaining safe points KNOWN, speeds still learned online; homogeneous baseline is offline-optimal"); out["known"] = {}
    for n, (a, r) in mixes.items():
        opt = cs.lp_mixed(a, r); L = [run(a[i], r[i], "lam+", Q) for i in range(N)]; lam = np.array([x[0] for x in L]); st = cs.static(a, r)
        hom = np.minimum(cs.homog(a), cs.homog(r)); g = 100 * (hom / lam - 1); q = 100 * (lam / opt - 1)
        o = dict(gap=med(q), gap_p90=float(np.percentile(q, 90)), static=med(100 * (st / opt - 1)), wins=float((g > .5).mean() * 100), gain=med(g), p10=float(np.percentile(g, 10)), p90=float(np.percentile(g, 90)), migrations=med([x[1] for x in L]), decisions=med([x[2] for x in L]))
        out["known"][n] = {k: round(v, 1) for k, v in o.items()}
        print(f"{n:5d} gap {o['gap']:+.1f}% (p90 {o['gap_p90']:+.1f}%)  oracle static {o['static']:+.1f}%   vs best homogeneous: wins {o['wins']:.1f}%, median {o['gain']:+.1f}% [{o['p10']:+.1f},{o['p90']:+.1f}]  migrations {o['migrations']:.0f} decisions {o['decisions']:.0f}")
    print("\nB2. as B, with speeds from a recorded progress clock"); out["clock"] = {}
    for n, (a, r) in mixes.items():
        opt = cs.lp_mixed(a, r); lam = np.array([run(a[i], r[i], "lam+", Q, known=True)[0] for i in range(N)]); st = cs.static(a, r)
        hom = np.minimum(cs.homog(a), cs.homog(r)); g = 100 * (hom / lam - 1); q = 100 * (lam / opt - 1); v = 100 * (st / lam - 1)
        o = dict(gap=med(q), gap_p90=float(np.percentile(q, 90)), wins=float((g > .5).mean() * 100), gain=med(g), p10=float(np.percentile(g, 10)), p90=float(np.percentile(g, 90)), vs_static=med(v))
        out["clock"][n] = {k: round(x, 1) for k, x in o.items()}
        print(f"{n:5d} gap {o['gap']:+.1f}% (p90 {o['gap_p90']:+.1f}%)   vs best homogeneous: wins {o['wins']:.1f}%, median {o['gain']:+.1f}% [{o['p10']:+.1f},{o['p90']:+.1f}]   vs oracle static {o['vs_static']:+.1f}%")
    print("\nC. robustness of LAM+ (6 tasks): true Arm cycles scaled, policy not told"); out["robust"] = {}
    for s in (0.75, 0.9, 1.0, 1.1, 1.25):
        _, a, r = cs.draw(np.random.default_rng(7), 6, N, s); a, r = a * W, r * W
        q = 100 * (np.array([run(a[i], r[i], "lam+", Q)[0] for i in range(N)]) / cs.lp_mixed(a, r) - 1)
        out["robust"][s] = [round(med(q), 1), round(float(np.percentile(q, 90)), 1)]; print(f"  x{s:.2f}: gap median {med(q):+.1f}%  p90 {np.percentile(q, 90):+.1f}%")
    nr = np.random.default_rng(5); _, a, r = cs.draw(np.random.default_rng(7), 6, N); a, r = a * W, r * W; opt = cs.lp_mixed(a, r)
    q = 100 * (np.array([run(a[i], r[i], "lam+", Q, noise=0.1, rng=nr)[0] for i in range(N)]) / opt - 1); out["noise10"] = round(med(q), 1)
    print(f"  10% noise on every speed measurement: gap median {med(q):+.1f}%")
    print("\nD. quantum sweep, LAM+ (6 tasks), decision cost charged: fixed vs adaptive run length"); out["quantum"] = {}
    for qn in (5e4, 1e5, 2e5, 5e5, 1e6):
        z = {}
        for ad in (False, True):
            L = [run(a[i], r[i], "lam+", qn, adaptive=ad) for i in range(N)]; z[ad] = [round(med([100 * (x[0] / o - 1) for x, o in zip(L, opt)]), 1), med([x[1] for x in L]), med([x[2] for x in L])]
        out["quantum"][int(qn)] = {"fixed": z[False], "adaptive": z[True]}
        print(f"  {qn/1e3:6.0f}k cycles ({qn/150e6*1e3:.2f} ms): fixed gap {z[False][0]:+.1f}% ({z[False][2]:.0f} decisions)   adaptive gap {z[True][0]:+.1f}% ({z[True][2]:.0f} decisions, {z[True][1]:.0f} migrations)")
    (ROOT / "results/online_study.json").write_text(json.dumps(out, indent=1))
if __name__ == "__main__": main()

#!/usr/bin/env python3
"""Trace-driven scheduling study for cross-ISA migration on RP2350.

Inputs are the MEASURED per-task costs from tests/xrt_cycles.c:
  Hazard3  : cycle-exact RTL (RP2350 configuration)
  Cortex-M33: picoem instruction-timing model (validation in results/README)
Each task is a chain of 32 steps (MIX: 8 phases x 4 steps alternating
float/integer). A step can run on either ISA; consecutive steps of one task
on different ISAs pay the measured migration cost (release on the old core
+ acquire on the new core). Two cores (one per ISA) run concurrently.
"""
import itertools, json, pathlib, sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
ARM, RV = 0, 1

def parse_h3(line):
    w = [int(x, 16) for x in line.split()[3:]]
    return w
def parse_arm(line):
    return [int(x) for x in line.split()[2:]]

def load_costs():
    h3 = parse_h3((ROOT / "bench/out/xrt_h3tb.txt").read_text().strip())
    am = parse_arm((ROOT / "bench/out/xrt_picoem_arm.txt").read_text().strip())
    c = {}
    for i, name in enumerate(["CRC", "FIR", "MIX"]):
        c[name] = (am[i], h3[i])
    c["MIX_float"] = (am[10], h3[10])
    c["MIX_int"] = (am[2] - am[10], h3[2] - h3[10])
    mig = {"release": (am[3] / 100, h3[3] / 100), "acquire": (am[4] / 100, h3[4] / 100),
           "decide": (am[5] / 100, h3[5] / 100), "roundtrip": (am[6] / 100, h3[6] / 100)}
    return c, mig

def build_tasks(c):
    """Return list of tasks; each task = list of (cost_arm, cost_rv) per step."""
    tasks = {}
    tasks["CRC"] = [(c["CRC"][0] / 32, c["CRC"][1] / 32)] * 32
    tasks["FIR"] = [(c["FIR"][0] / 32, c["FIR"][1] / 32)] * 32
    mix = []
    for ph in range(8):
        k = "MIX_float" if ph % 2 == 0 else "MIX_int"
        mix += [(c[k][0] / 16, c[k][1] / 16)] * 4          # 16 steps of each kind
    tasks["MIX"] = mix
    return tasks

def simulate(tasks, choose, mig_cost):
    """Event-driven simulation of 2 cores. choose(core, now, free, ready) -> task or None."""
    names = list(tasks)
    nxt = {n: 0 for n in names}; last = {n: None for n in names}
    busy_until = [0.0, 0.0]; running = [None, None]; avail = {n: 0.0 for n in names}
    migrations = 0; finish = 0.0; work = [0.0, 0.0]
    while any(nxt[n] < len(tasks[n]) for n in names):
        core = 0 if busy_until[0] <= busy_until[1] else 1
        now = busy_until[core]
        for cc in (0, 1):                      # retire steps that have finished by now
            if running[cc] is not None and busy_until[cc] <= now:
                running[cc] = None
        ready = [n for n in names if nxt[n] < len(tasks[n]) and n not in running and avail[n] <= now]
        pick = choose(core, now, busy_until, ready, tasks, nxt, last) if ready else None
        if pick is None:
            # idle until the other core frees something (or forever if nothing left for us)
            other = busy_until[1 - core]
            pend = [avail[n] for n in names if nxt[n] < len(tasks[n]) and avail[n] > now]
            cand = [x for x in [other] + pend if x > now]
            if not cand:
                busy_until[core] = float("inf")
                if all(b == float("inf") for b in busy_until):
                    raise RuntimeError("scheduler deadlock")
                continue
            busy_until[core] = min(cand); continue
        cost = tasks[pick][nxt[pick]][core]
        if last[pick] is not None and last[pick] != core:
            cost += mig_cost["release"][last[pick]] + mig_cost["acquire"][core]; migrations += 1
        running[core] = pick; last[pick] = core; nxt[pick] += 1
        busy_until[core] = now + cost; avail[pick] = now + cost; work[core] += cost
        finish = max(finish, now + cost)
        if busy_until[1 - core] == float("inf"):   # wake a parked core when this step ends
            busy_until[1 - core] = now + cost
    makespan = finish
    return makespan, migrations, work

def pinned(assign):
    def choose(core, now, bu, ready, tasks, nxt, last):
        mine = [n for n in ready if assign[n] == core]
        return mine[0] if mine else None
    return choose

def phase_affinity(core, now, bu, ready, tasks, nxt, last):
    """Each step runs on the ISA where it is cheaper (no load balancing)."""
    mine = [n for n in ready if (0 if tasks[n][nxt[n]][0] <= tasks[n][nxt[n]][1] else 1) == core]
    return mine[0] if mine else None

def eft(core, now, bu, ready, tasks, nxt, last):
    """Work-conserving earliest-finish-time: take the ready step with the best
    cost ratio for this core, unless the other core would finish it sooner."""
    other = 1 - core
    best, bestr = None, None
    for n in ready:
        c_me, c_ot = tasks[n][nxt[n]][core], tasks[n][nxt[n]][other]
        if now + c_me > max(bu[other], now) + c_ot:   # other core finishes it sooner
            continue
        r = c_me / c_ot
        if bestr is None or r < bestr: best, bestr = n, r
    return best

def plan_policy(plan):
    """Follow a precomputed per-step ISA plan {task: [isa per step]}."""
    def choose(core, now, bu, ready, tasks, nxt, last):
        mine = [n for n in ready if plan[n][nxt[n]] == core]
        if not mine: return None
        # run the task with the most remaining work on this core first
        return max(mine, key=lambda n: sum(tasks[n][i][core] for i in range(nxt[n], len(tasks[n])) if plan[n][i] == core))
    return choose

def lp_bound(tasks):
    """Lower bound: divisible load, chain dependencies ignored."""
    steps = [s for t in tasks.values() for s in t]
    steps.sort(key=lambda s: s[0] / s[1])
    best = float("inf")
    for k in range(len(steps) + 1):          # first k steps to Arm, rest to RV (+ fractional boundary)
        a = sum(s[0] for s in steps[:k]); r = sum(s[1] for s in steps[k:])
        best = min(best, max(a, r))
        if k < len(steps):                   # fractional split of step k
            s = steps[k]; a2 = a; r2 = r
            # x of step k on Arm: a + x*s0 = r - x*s1  ->  x = (r-a)/(s0+s1)
            x = (r - a) / (s[0] + s[1])
            if 0 <= x <= 1: best = min(best, a + x * s[0])
    return best

def optimise_plan(tasks, mig, start, iters=4000):
    """Hill climbing over per-step ISA choices, objective = simulated makespan."""
    import random
    rnd = random.Random(1)
    plan = {n: list(v) for n, v in start.items()}
    cur = simulate(tasks, plan_policy(plan), mig)[0]
    names = list(tasks)
    for _ in range(iters):
        n = rnd.choice(names); i = rnd.randrange(len(tasks[n])); j = min(len(tasks[n]), i + rnd.choice([1, 2, 4, 8]))
        old = plan[n][i:j]; plan[n][i:j] = [1 - x for x in old]
        m = simulate(tasks, plan_policy(plan), mig)[0]
        if m <= cur: cur = m
        else: plan[n][i:j] = old
    return plan

def main():
    c, mig = load_costs()
    tasks = build_tasks(c)
    res = {}
    res["Arm only"] = simulate(tasks, pinned({n: ARM for n in tasks}), mig)
    res["RISC-V only"] = simulate(tasks, pinned({n: RV for n in tasks}), mig)
    best = None
    for combo in itertools.product([ARM, RV], repeat=len(tasks)):
        a = dict(zip(tasks, combo)); r = simulate(tasks, pinned(a), mig)
        if best is None or r[0] < best[1][0]: best = (a, r)
    res["best static (no migration)"] = best[1]
    res["phase affinity (migration)"] = simulate(tasks, phase_affinity, mig)
    res["EFT dynamic (migration)"] = simulate(tasks, eft, mig)
    start = {n: [best[0][n]] * len(tasks[n]) for n in tasks}
    plan = optimise_plan(tasks, mig, start)
    res["optimised plan (migration)"] = simulate(tasks, plan_policy(plan), mig)
    bound = lp_bound(tasks)
    base = res["best static (no migration)"][0]
    out = {"inputs_cycles": c, "migration_cycles": mig,
           "best_static_assignment": {k: ("Arm" if v == ARM else "RISC-V") for k, v in best[0].items()},
           "policies": {}}
    print(f"{'policy':30s} {'makespan(Mcyc)':>14s} {'vs best static':>14s} {'migrations':>10s}  util Arm/RV")
    for k, (m, nm, w) in res.items():
        u = f"{100*w[0]/m:.0f}%/{100*w[1]/m:.0f}%"
        print(f"{k:30s} {m/1e6:14.3f} {100*(base-m)/base:+13.1f}% {nm:10d}  {u}")
        out["policies"][k] = {"makespan_cycles": round(m), "improvement_vs_best_static_pct": round(100*(base-m)/base, 1),
                              "migrations": nm, "util_arm_pct": round(100*w[0]/m, 1), "util_rv_pct": round(100*w[1]/m, 1)}
    print(f"{'lower bound (divisible load)':30s} {bound/1e6:14.3f} {100*(base-bound)/base:+13.1f}%")
    out["lower_bound_cycles"] = round(bound)
    out["optimised_plan"] = {n: "".join("A" if x == ARM else "R" for x in v) for n, v in plan.items()}
    print("optimised plan (A=Arm, R=RISC-V):", out["optimised_plan"])
    print("best static:", out["best_static_assignment"])
    print("migration cost (cycles) Arm/RV:", {k: v for k, v in mig.items()})
    # Sensitivity: the Cortex-M33 costs come from a timing model; rescale them
    # by +/-25% (the model's observed error band) and re-run the comparison.
    print("\nsensitivity to the M33 timing model (Arm costs scaled):")
    out["sensitivity"] = {}
    for sc in (0.75, 0.9, 1.0, 1.1, 1.25):
        ts = {n: [(a * sc, r) for a, r in v] for n, v in tasks.items()}
        bs = min((simulate(ts, pinned(dict(zip(ts, cb))), mig)[0], cb) for cb in itertools.product([ARM, RV], repeat=3))
        e = simulate(ts, eft, mig)[0]
        pl = optimise_plan(ts, mig, {n: [bs[1][i]] * len(ts[n]) for i, n in enumerate(ts)}, iters=2000)
        o = simulate(ts, plan_policy(pl), mig)[0]
        lb = lp_bound(ts)
        g = lambda m: round(100 * (bs[0] - m) / bs[0], 1)
        print(f"  x{sc:.2f}: best static {bs[0]/1e6:.3f}M | EFT {g(e):+.1f}% | optimised {g(o):+.1f}% | bound {g(lb):+.1f}%")
        out["sensitivity"][str(sc)] = {"best_static": round(bs[0]), "eft_pct": g(e), "optimised_pct": g(o), "bound_pct": g(lb)}
    (ROOT / "results").mkdir(exist_ok=True)
    (ROOT / "results" / "scheduling_study.json").write_text(json.dumps(out, indent=1))

if __name__ == "__main__":
    main()

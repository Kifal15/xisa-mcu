#!/usr/bin/env python3
"""Tables for redundant execution (results/raw/dmr/*). usage: dmr_table.py [--partial] > results/dmr_tables.txt

The logs are checked first against the plan in cosim/dmr_run.py. The script stops if a
case has a duplicate, missing or unexpected id, a line has an unknown label or outcome,
or a planned log does not exist (--partial: missing ids and logs are only reported)."""
import collections, gzip, math, os, re, statistics as st, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "../cosim"))
import dmr_run
RAW = os.path.join(os.path.dirname(os.path.abspath(__file__)), "../results/raw/dmr/")
TASKS = ["queens", "qsort", "fft-f32", "expr", "sha256", "pipeline", "limiter"]
PAIRS = {"am": "Arm+RISC-V", "aa": "Arm+Arm", "rr": "RISC-V+RISC-V"}

def rows(name):
    p = RAW + name
    if os.path.exists(p): return open(p).read().splitlines()
    return gzip.open(p + ".gz", "rt").read().splitlines() if os.path.exists(p + ".gz") else []
def check(partial):
    err, warn = [], []
    for stage in dmr_run.CAMPAIGNS:
        want = {}
        for log, prefix, n in dmr_run.cases(stage): want.setdefault(log, {})[prefix] = n
        for log, cases in want.items():
            R = rows(log + ".csv")
            if not R: warn.append(f"{log}: not run"); continue
            ids = collections.defaultdict(collections.Counter)
            for l in R:
                h = l.split(","); ids[",".join(h[:4])][h[4]] += 1
                if h[5] not in ORDER: err.append(f"{log}: unknown outcome in: {l[:80]}")
            for p in set(ids) - set(cases): err.append(f"{log}: unexpected label {p}, {sum(ids[p].values())} lines")
            for p, n in cases.items():
                full = {str(i) for i in range(n)}; have = ids.get(p, {})
                dup = [i for i, c in have.items() if c > 1]; odd = set(have) - full; miss = full - set(have)
                if dup: err.append(f"{log}: {p}: {len(dup)} duplicate ids, e.g. {dup[:3]}")
                if odd: err.append(f"{log}: {p}: {len(odd)} unexpected ids, e.g. {sorted(odd)[:3]}")
                if miss: warn.append(f"{log}: {p}: {len(miss)} of {n} ids missing")
    # the same mutants must have been used on every configuration
    M = {}
    for log in ("e3", "e3_unprotected"):
        for l in rows(log + ".csv"):
            h = l.split(","); k = (h[2], h[4]); w = h[7]
            if h[5] != "SIMULATOR-ABORT" and M.setdefault(k, w) != w: err.append(f"{log}: mutant {k} is {w} here and {M[k]} elsewhere")
    for x in warn: print(("note: " if partial else "ERROR: ") + x, file=sys.stderr)
    for x in err: print("ERROR: " + x, file=sys.stderr)
    if err or (warn and not partial): sys.exit(f"{len(err)} errors, {len(warn)} missing: no tables written")
def fields(l):
    d = {"hd": l.split(",")}; m = re.search(r"end=(\d+)", l); d["end"] = int(m[1]) if m else 0
    m = re.search(r"gold=(\d+)", l); d["gold"] = int(m[1]) if m else 0
    m = re.search(r",t=(\d+)", l); d["t"] = int(m[1]) if m else 0
    m = re.search(r"solo=(\d)", l); d["solo"] = int(m[1]) if m else 0
    m = re.search(r"crash=(\w+)/(\w+)", l); d["crash"] = (int(m[1], 16), int(m[2], 16)) if m else (0, 0)
    for k in (0, 1):
        m = re.search(rf",c{k}:([^,]*)", l)
        if m: d[k] = {a: int(b, 16 if a == "bad" else 10) for a, b in (x.split("=") for x in m[1].split(":"))}
    return d
def ci(k, n, z=1.96):                       # Wilson score interval, in percent
    if not n: return "-"
    p = k / n; c = (p + z * z / (2 * n)) / (1 + z * z / n); h = z * math.sqrt(p * (1 - p) / n + z * z / (4 * n * n)) / (1 + z * z / n)
    return f"{max(0, 100 * (c - h)):.3f}-{100 * (c + h):.3f}%"

def e1():
    R = {l.split("|")[0]: fields(l.split("|")[1]) for l in rows("e1.txt")}
    if not R: return
    bad = [k for k in R if not re.search(r",OK,", ",".join(R[k]["hd"]))]
    n = sum(d[0]["n"] for k, d in R.items() if k.startswith("dmr"))
    print(f"== E1 fault-free: {sum(k.startswith('dmr') for k in R)} redundant runs, {n} comparisons, runs with a false alarm or a wrong result: {len(bad)} {bad if bad else ''}\n")
    alone = collections.defaultdict(lambda: 1)
    for k, d in R.items():
        if k.startswith("alone"): _, p, t, a = k.split(","); alone[(p, a, int(t))] = d[int(a)]["t1"] - d[int(a)]["t0"]        # measured in the same pair, so with the same images and the same idle neighbour
    print("Cycles of the unprotected task on one core:"); print("  " + "  ".join(f"{TASKS[t]} {alone[('am', '0', t)]}/{alone[('am', '1', t)]}" for t in range(6)) + "   (Arm/RISC-V)\n")
    ivs = sorted({int(k.split(",")[3]) for k in R if k.startswith("dmr")})
    print("Time added by redundancy, in % of the unprotected run time on the slower of the two cores (cycles in brackets per checkpoint).\nwaiting: what is left after comparing and saving, i.e. intervals that last as long as the slower core of each interval, barriers, start.\nfaster core idle: share of the run that the core with less work spends waiting at the rendezvous.")
    print(f"{'pair':14s} {'task':9s} {'interval':>8s} {'ckpts':>5s} {'words':>6s} {'total cyc':>9s} {'vs alone':>8s} {'waiting':>8s} {'compare':>14s} {'save':>13s} {'faster core idle':>17s}")
    agg = collections.defaultdict(list)
    for p in ("am", "aa", "rr"):
        for t in range(6):
            for iv in ivs:
                d, q = R.get(f"dmr,{p},{t},{iv},0"), R.get(f"dmr,{p},{t},{iv},2")
                if not d or not q: continue
                T = max(d[0]["t1"], d[1]["t1"]) - min(d[0]["t0"], d[1]["t0"]); T2 = max(q[0]["t1"], q[1]["t1"]) - min(q[0]["t0"], q[1]["t0"])
                slow = max(alone[(p, "0", t)], alone[(p, "1", t)])
                nc = d[0]["n"]; cmp_ = min(q[0]["cmp"], q[1]["cmp"]); save = T - T2; wait = T - slow - cmp_ - save       # what is left: intervals that end at the slower of two cores, start
                agg[p, iv].append((T / slow - 1, wait / slow, cmp_ / slow, save / slow))
                print(f"{PAIRS[p]:14s} {TASKS[t]:9s} {iv if iv < 10**6 else 'end only':>8} {nc:5d} {d[0]['words'] // nc:6d} {T:9d} {100 * (T / slow - 1):7.1f}% {100 * wait / slow:7.1f}% {100 * cmp_ / slow:6.1f}% [{cmp_ // nc:5d}] {100 * save / slow:5.1f}% [{save // nc:5d}] {100 * max(d[0]['wait'], d[1]['wait']) / T:16.0f}%")
    print("\nMedian over the six tasks"); print(f"{'pair':14s} {'interval':>8s} {'added':>7s} {'waiting':>8s} {'compare':>8s} {'save':>6s}")
    for (p, iv), v in sorted(agg.items(), key=lambda x: (list(PAIRS).index(x[0][0]), x[0][1])):
        print(f"{PAIRS[p]:14s} {iv if iv < 10**6 else 'end only':>8} " + " ".join(f"{100 * st.median(x[i] for x in v):6.1f}%" for i in range(4)))
    print("\nTime from start to released result at interval 4, in cycles and relative to the unprotected task on one Arm core")
    for t in range(6):
        v = {p: R[f"dmr,{p},{t},4,0"] for p in PAIRS if f"dmr,{p},{t},4,0" in R}
        if len(v) == 3:
            c = {p: max(d[0]["t1"], d[1]["t1"]) - min(d[0]["t0"], d[1]["t0"]) for p, d in v.items()}
            print(f"  {TASKS[t]:9s} unprotected {alone[('aa', '0', t)]}  " + "  ".join(f"{PAIRS[p]} {c[p]}" for p in PAIRS) + f"   relative " + " / ".join(f"{c[p] / alone[('aa', '0', t)]:.2f}" for p in PAIRS))
    print()

ORDER = ["MASKED", "RECOVERED", "RECOVERED-ALONE", "STOPPED", "DISPUTED", "NO-VALID-COPY", "BOTH-CRASHED", "HANG", "CRASH", "SILENT-WRONG", "SIMULATOR-ABORT"]
def table(name, title, by_task=False, split=None):
    C = collections.defaultdict(collections.Counter)
    for l in rows(name):
        h = l.split(","); key = (h[1], h[0]) + ((h[2],) if by_task else ()) + ((split(l),) if split else ()); C[key][h[5]] += 1
    if not C: return
    print(f"== {title}"); cols = [c for c in ORDER if any(c in v for v in C.values())]; extra = {c for v in C.values() for c in v} - set(ORDER)
    print(f"{'configuration':34s} {'runs':>6s} " + " ".join(f"{c.lower():>15s}" for c in cols) + f"  {'silent wrong, 95% CI':>22s}")
    tot = collections.defaultdict(collections.Counter)
    for k in sorted(C):
        v = C[k]; n = sum(v.values()); tot[k[0]].update(v)
        print(f"{' '.join(k):34s} {n:6d} " + " ".join(f"{v[c]:15d}" for c in cols) + f"  {ci(v['SILENT-WRONG'], n):>22s}")
    for k, v in tot.items():
        n = sum(v.values()); print(f"{k + ' all':34s} {n:6d} " + " ".join(f"{v[c]:15d}" for c in cols) + f"  {ci(v['SILENT-WRONG'], n):>22s}")
    if extra: print("unexpected lines:", extra)
    print()
NAMES = [("no effect", ["MASKED"]), ("rolled back", ["RECOVERED"]), ("surviving core", ["RECOVERED-ALONE"]), ("stopped safely", ["STOPPED", "DISPUTED", "NO-VALID-COPY", "BOTH-CRASHED"]), ("crash", ["CRASH"]), ("hang", ["HANG"]), ("silent wrong", ["SILENT-WRONG"])]
def summary(title, groups):                 # groups: (name, [outcomes])
    print(f"== {title}"); print(f"{'':28s} {'runs':>6s} " + " ".join(f"{n:>15s}" for n, _ in NAMES) + f"  {'silent wrong, 95% CI':>20s}")
    for name, out in groups:
        if not out: continue
        c = collections.Counter(out); n = len(out); v = [sum(c[x] for x in o) for _, o in NAMES]; assert sum(v) == n, c
        print(f"{name:28s} {n:6d} " + " ".join(f"{x:6d} ({100 * x / n:5.1f}%)" for x in v) + f"  {ci(v[-1], n):>20s}")
    print()
def outcomes(name, pair): return [l.split(",")[5] for l in rows(name) if l.split(",")[1] == pair]
def e3():
    if not rows("e3.csv"): return
    U = {(h[2], h[4]): h[5] for h in (l.split(",") for l in rows("e3_unprotected.csv"))}
    R = {p: {(h[2], h[4]): h[5] for h in (l.split(",") for l in rows("e3.csv")) if h[1] == p} for p in ("aa", "am")}; eff = [k for k in U if U[k] != "MASKED"]
    if U: print(f"E3: {len(eff)} of {len(U)} mutations change the behaviour of the unprotected task on one Arm core: {dict(collections.Counter(U[k] for k in eff))}")
    for title, keys in (("E3 mutations that change the unprotected Arm task", eff), ("E3 mutations without effect on the unprotected Arm task", [k for k in U if U[k] == "MASKED"])):
        summary(title, [("unprotected Arm", [U[k] for k in keys])] + [(PAIRS[p], [R[p][k] for k in keys if k in R[p]]) for p in ("aa", "am")])
    # only the mutants that give a plausible but wrong result when unprotected
    w = [k for k in U if U[k] == "SILENT-WRONG"]; summary("E3 mutations that make the unprotected Arm task silently wrong", [(PAIRS[p], [R[p][k] for k in w if k in R[p]]) for p in ("aa", "am")])
E5 = [("one Arm core, unprotected", "alone"), ("Arm+Arm, same code", "aa"), ("Arm+Arm, -O2 and -O1", "aa1"), ("Arm+Arm, -O2 and -O0", "aa0"), ("Arm+RISC-V", "am"), ("Arm+RISC-V, half checks", "am_half")]
def e5():
    for sc, title in (("kind", "one bit misread in every instruction of one kind"), ("word", "one bit misread in every instruction with one encoding"), ("nop", "every instruction of one kind has no effect")):
        T = {t: {(h[2], h[4]): h for h in (l.split(",") for l in rows(f"e5_{sc}_{t}.csv"))} for _, t in E5}
        if not T["am"]: continue
        for t in T:
            for k, h in T[t].items():
                if h[7].split(":")[:2] != T["aa"][k][7].split(":")[:2]: sys.exit(f"e5_{sc}_{t}: {k} is {h[7]} here and {T['aa'][k][7]} in aa")
        summary(f"E5 decoder error in every Arm core, runtime included: {title}", [(n, [h[5] for h in T[t].values()]) for n, t in E5])
        w = [k for k, h in T["alone"].items() if h[5] == "SILENT-WRONG"]
        summary("   ... of these, the errors that make one unprotected Arm core silently wrong", [(n, [T[t][k][5] for k in w]) for n, t in E5[1:] if T[t]])
    D = {l.split("|")[0]: fields(l.split("|")[1]) for l in rows("e1_diverse.txt")}; A = {l.split("|")[0]: fields(l.split("|")[1]) for l in rows("e1.txt")}
    if D and A:
        print("Time of two Arm cores with differently compiled code at interval 4, relative to one unprotected Arm core (-O2)")
        for b, n in (("dmr_1", "-O2 and -O1"), ("dmr_0", "-O2 and -O0")): print(f"  {n:14s}" + "  ".join(f"{TASKS[t]} {D[f'dmr,{b},{t},4']['gold'] / A[f'alone,aa,{t},0']['gold']:.2f}" for t in range(6)))
        print()
def region(l): m = re.search(r",core\d,(ctx|arena|buf)", l); return m[1] if m else "-"

def recovery():
    D = collections.defaultdict(list); L = collections.defaultdict(list)
    for l in rows("e2.csv"):
        if ",RECOVERED," in l:
            d = fields(l); T = max(d[0]["t1"], d[1]["t1"]) - min(d[0]["t0"], d[1]["t0"]); D[d["hd"][1]].append(100 * (T / d["gold"] - 1)); L[d["hd"][1]].append(max(d[0]["det"], d[1]["det"]) - d["t"])
    for p in D: print(f"  rollback, {PAIRS[p]}: median extra time {st.median(D[p]):.0f}% of a fault-free run (max {max(D[p]):.0f}%), median time from fault to detection {st.median(L[p]):.0f} cycles")
def e4():
    R = [l for l in rows("e4.csv")]
    if not R: return
    print("== E4 failover: one core stops for good (kill) or takes a fault (trap) at a random time"); G = collections.defaultdict(list); bad = 0
    for l in R:
        d = fields(l); h = d["hd"]
        if h[5] == "SIMULATOR-ABORT": bad += 1; continue
        k = int(h[6][-1]); s = 1 - k; lost = ("Arm" if h[1][k] == "a" else "RISC-V"); surv = "Arm" if (h[1][s] == "a") else "RISC-V"
        G[h[0], PAIRS[h[1]], lost, surv].append((h[5], d[s]["res"] - d["t"] if d["solo"] and d[s]["res"] else None, d["end"] - d["t"], d["gold"]))
    print(f"{'failure':6s} {'pair':14s} {'lost':>7s} {'survivor':>8s} {'trials':>6s} {'correct':>7s} {'wrong':>5s} {'other':>5s}  failure to resumed execution, cycles: median / 90% / max")
    for k, v in sorted(G.items()):
        ok = sum(x[0] in ("RECOVERED-ALONE", "MASKED", "RECOVERED") for x in v); w = sum(x[0] == "SILENT-WRONG" for x in v); r = sorted(x[1] for x in v if x[1] is not None)
        print(f"{k[0]:6s} {k[1]:14s} {k[2]:>7s} {k[3]:>8s} {len(v):6d} {ok:7d} {w:5d} {len(v) - ok - w:5d}  {int(st.median(r))} / {r[int(.9 * (len(r) - 1))]} / {r[-1]}")
    n = collections.Counter((h[5], h[1]) for h in (l.split(",") for l in R)); print("  outcomes:", ", ".join(f"{b} {a} {c}" for (a, b), c in sorted(n.items())))
    if bad: print("simulator aborts:", bad)
    print()
def audit():
    R = [l.split("|") for l in rows("audit.txt")]
    if not R: return
    print("== What differs between the replicas (every call a coroutine, comparison at every safe point)")
    print(f"{'build':22s} {'pair':14s} {'task':9s} {'compared':>9s} {'words':>9s} {'pointers':>9s} {'frame headers':>13s} {'other code ptr':>14s} {'unexplained':>11s}  result")
    N = {"dmr_fa": "frames not cleared", "dmr_faz": "frames cleared", "dmr_f": "final (no audit)"}
    for k, l in R:
        b, p, t = k.split(","); d = fields(l); m = re.search(r"audit=ptr(\d+):hdr(\d+):stale(\d+)", l); q = re.search(r"nlog=(\d+)", l)
        a = [str(int(x) // 2) for x in m.groups()] if m else ["-"] * 3        # both cores compare, and count, every word
        print(f"{N[b]:22s} {PAIRS[p]:14s} {TASKS[int(t)]:9s} {d[0]['n']:9d} {d[0]['words']:9d} {a[0]:>9s} {a[1]:>13s} {a[2]:>14s} {(q[1] if q else '0') if m else '-':>11s}  {l.split(',')[5]}")
    print()
if __name__ == "__main__":
    check("--partial" in sys.argv); audit(); e1()
    if rows("e2.csv"): summary("E2 transient faults: totals", [("redundant, all pairs", sum((outcomes("e2.csv", p) for p in PAIRS), []))] + [("  " + PAIRS[p], outcomes("e2.csv", p)) for p in PAIRS] + [("unprotected, Arm", outcomes("e2_unprotected.csv", "aa-alone0")), ("unprotected, RISC-V", outcomes("e2_unprotected.csv", "am-alone1"))])
    table("e2.csv", "E2 transient faults, redundant execution"); recovery(); print()
    table("e2.csv", "E2 by the place of the flipped memory bit", split=region)
    table("e2_big.csv", "E2 larger sample on the pair that simulates fast (other seed)")
    table("e2_unprotected.csv", "E2 the same faults in the unprotected task (alone0: Arm, alone1: RISC-V)")
    table("e2_noprot.csv", "Ablation: no write protection between the cores")
    table("e2_nozero.csv", "Ablation: frames not cleared at allocation")
    e3(); table("e3.csv", "E3 one-bit mutation of one executed task instruction in every Arm image"); table("e3.csv", "E3 by task", by_task=True)
    if rows("e3_new.csv"): summary("E3 second set of mutations, drawn after the last change to the runtime", [(PAIRS[p], outcomes("e3_new.csv", p)) for p in ("aa", "am")])
    table("e3_checker.csv", "E3 the same in the checker (coro/xdmr.h) of every Arm image")
    for l in rows("e3_vsel.csv"): print("VSEL decoding error in every Arm core:", ",".join(l.split(",")[1:6]))
    e5(); e4()

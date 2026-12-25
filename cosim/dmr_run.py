#!/usr/bin/env python3
"""Redundant-execution experiments (E1-E4). Logs go to results/raw/dmr/.

usage: dmr_run.py STAGE [minutes]      stages: build calib audit e1 e1half e2 e2base aabig noprot nozero e3 e3base e3new e3rt vsel e4 dec decbase nop nopbase half e1div
Every stage can be interrupted and started again: finished runs are skipped.
One simulation at a time; after build and calib different stages may run in parallel
(e3base after e3, decbase after dec, nopbase after nop). analysis/dmr_table.py turns the logs into tables."""
import os, re, subprocess, sys, time
HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.dirname(HERE)
RAW = os.path.join(ROOT, "results/raw/dmr"); os.makedirs(RAW, exist_ok=True)
SIM = os.environ.get("XCOSIM", os.path.join(HERE, "xcosim"))
TASKS = ["queens", "qsort", "fft-f32", "expr", "sha256", "pipeline", "limiter"]
BUF = {"dmr": [0, 6000, 4096, 0, 4096, 1024, 256], "dmr_s": [0, 1200, 1024, 0, 768, 256, 256]}
BUF["dmr_snz"] = BUF["dmr_s1"] = BUF["dmr_s0"] = BUF["dmr_s"]; BUF["dmr_nz"] = BUF["dmr"]; BUF["dmr_1"] = BUF["dmr_0"] = BUF["dmr_f"] = BUF["dmr_fa"] = BUF["dmr_faz"] = BUF["dmr"]
IMG = {"am": ("a0", "r1"), "aa": ("a0", "a1"), "rr": ("r0", "r1")}
T_END = time.time() + 60 * 9

def build(name, **env):
    subprocess.run(["bash", os.path.join(HERE, "build_dmr.sh")], env={**os.environ, "OUT": f"../build/{name}", **env}, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
def refs(b): return re.findall(r"0x[0-9a-f]{8}", open(f"{ROOT}/build/{b}/xc_ref.h").read())
def sim(b, pair, kind, out=None, **kv):
    d = f"{ROOT}/build/{b}/"; left = T_END - time.time()
    if left <= 0: print("time is up; run again to continue"); sys.exit(3)
    cmd = ["nice", "-n", "5", SIM, pair, d + IMG[pair][0] + ".bin", d + IMG[pair][1] + ".bin", "0x20060000", "2000000000", "--banks", "--dmr", f"kind={kind}", f"buf={BUF[b][kind]}", f"ref={refs(b)[kind]}", f"syms={d}a0.syms"]
    if out: cmd.append(f"out={out}")
    p = subprocess.Popen(cmd + [f"{k}={v}" for k, v in kv.items()], stdout=subprocess.PIPE, text=True, start_new_session=True)
    try: return p.communicate(timeout=left)[0]
    except subprocess.TimeoutExpired:
        os.killpg(p.pid, 9); p.wait(); print("time is up; run again to continue"); sys.exit(3)
def once(log, key, *a, **kv):                       # one fault-free run, kept in `log`
    if os.path.exists(log):
        for l in open(log):
            if l.startswith(key + "|"): return l
    l = key + "|" + (sim(*a, exp="none", **kv).strip() or "NO OUTPUT") + "\n"; open(log, "a").write(l); return l
def limits(b, pair, kind, interval):                # time-outs: twice the longest fault-free interval of each core; in the runtime, four comparisons
    l = once(f"{RAW}/calibration.txt", f"{b},{pair},{kind},{interval}", b, pair, kind, interval=interval)
    w = [int(x) for x in re.findall(r":maxr=(\d+)", l)]; c = re.findall(r":cmp=(\d+):n=(\d+)", l)
    return dict(interval=interval, run0=2 * w[0] + 2000, run1=2 * w[1] + 2000, sync=4 * max(int(x) // int(n) for x, n in c) + 4000)

def e1(flags=(0, 2), ivs=(1, 2, 4, 8, 1000000)):
    log = f"{RAW}/e1.txt"
    for pair in ("aa", "am", "rr"):
        for k in range(6):
            for a in ((0, 1) if pair == "am" else (0,)): once(log, f"alone,{pair},{k},{a}", "dmr", pair, k, mode=1, alone=a)
            for iv in ivs:
                for f in flags: once(log, f"dmr,{pair},{k},{iv},{f}", "dmr", pair, k, interval=iv, flags=f)
    print("e1 complete")

# Fault-injection campaigns: (log, build, pair, unprotected core or None, experiments, tasks, runs per case, seed, options).
# NKIND: kinds of instructions each task executes (opclass.py; the simulator stops if there are fewer).
# analysis/dmr_table.py checks the logs against this list: every id of every case exactly once and nothing else.
NKIND = {0: 53, 1: 65, 2: 75, 3: 47, 4: 64, 5: 68, 6: 70}
ALL6, ALL7, MEM, REG = range(6), range(7), ["sram", "load"], ["sram", "load", "reg"]
CAMPAIGNS = {
    "e2":     [("e2", "dmr_s", p, None, MEM if p == "rr" else REG, ALL6, 300, 2350, {}) for p in ("am", "aa", "rr")],
    "e2base": [("e2_unprotected", "dmr_s", "aa", 0, REG, ALL6, 300, 2350, {}), ("e2_unprotected", "dmr_s", "am", 1, MEM, ALL6, 300, 2350, {})],
    "aabig":  [("e2_big", "dmr_s", "aa", None, REG, ALL6, 1000, 78, {})],                # many more faults on the pair that simulates fast
    "noprot": [("e2_noprot", "dmr_s", "aa", None, REG, ALL6, 500, 2350, {"protect": 0}), ("e2_noprot", "dmr_s", "am", None, REG, ALL6, 100, 2350, {"protect": 0})],
    "nozero": [("e2_nozero", "dmr_snz", "aa", None, REG, ALL6, 300, 2350, {})],
    "e3":     [("e3", "dmr_s", p, None, ["mut"], ALL7, 100, 2350, {}) for p in ("aa", "am")],
    "e3new":  [("e3_new", "dmr_s", p, None, ["mut"], ALL7, 100, 9001, {}) for p in ("aa", "am")],          # drawn after the last change to the runtime
    "e3base": [("e3_unprotected", "dmr_s", "aa", 0, ["mut"], ALL7, 100, 2350, {})],      # the same mutants in the unprotected Arm task
    "e3rt":   [("e3_checker", "dmr_s", p, None, ["mut"], ALL7, 50, 2350, {"scope": "runtime"}) for p in ("aa", "am")],
    # Decoder errors in every Arm core. dmr_s1, dmr_s0: the task code of core 1 is compiled with -O1 or -O0 instead of -O2.
    "dec":     [(f"e5_{sc}_{t}", b, p, None, ["dec"], ALL7, 500, 3141, {"scope": sc}) for sc in ("kind", "word") for t, b, p in (("aa", "dmr_s", "aa"), ("aa1", "dmr_s1", "aa"), ("aa0", "dmr_s0", "aa"), ("am", "dmr_s", "am"))],
    "decbase": [(f"e5_{sc}_alone", "dmr_s", "aa", 0, ["dec"], ALL7, 500, 3141, {"scope": sc}) for sc in ("kind", "word")],
    # ... and every instruction of one kind without effect: all kinds that the task executes.
    "nop":     [(f"e5_nop_{t}", b, p, None, ["nop"], ALL7, NKIND, 99, {}) for t, b, p in (("aa", "dmr_s", "aa"), ("aa1", "dmr_s1", "aa"), ("aa0", "dmr_s0", "aa"), ("am", "dmr_s", "am"))],
    # The same with each core checking only one half in normal rounds (XD_F_HALF).
    "half":    [("e5_kind_am_half", "dmr_s", "am", None, ["dec"], ALL7, 500, 3141, {"scope": "kind", "flags": 1}), ("e5_nop_am_half", "dmr_s", "am", None, ["nop"], ALL7, NKIND, 99, {"flags": 1})],
    "nopbase": [("e5_nop_alone", "dmr_s", "aa", 0, ["nop"], ALL7, NKIND, 99, {})],
    "vsel":   [("e3_vsel", "dmr_s", p, None, ["vsel"], [6], 1, 1, {}) for p in ("aa", "am")] + [("e3_vsel", "dmr_s", "aa", 0, ["vsel"], [6], 1, 1, {})],
    "e4":     [("e4", "dmr_s", p, None, ["kill", "trap"], ALL6, 20, 2350, {}) for p in ("am", "aa", "rr")],
}
INTERVAL = 2
count = lambda n, k: n[k] if isinstance(n, dict) else n         # runs per case, or a number for each task
def cases(stage):                                   # (log, line prefix, number of runs) of every case of a stage
    for log, b, pair, core, exps, tasks, n, seed, kv in CAMPAIGNS[stage]:
        for e in exps:
            for k in tasks: yield log, f"{e},{pair}{'' if core is None else f'-alone{core}'},k{k},i{INTERVAL if core is None else 1}", count(n, k)
def campaign(stage):
    top = max(count(c[6], k) for c in CAMPAIGNS[stage] for k in c[5]); step = max(50, top // 12)       # in rounds, so that an interrupted campaign is still balanced
    for i in range(step, top + step, step):
        for log, b, pair, core, exps, tasks, n, seed, kv in CAMPAIGNS[stage]:
            for e in exps:
                for k in tasks:
                    if i - step >= count(n, k): continue
                    cfg = limits(b, pair, k, INTERVAL) if core is None else dict(mode=1, alone=core)
                    if exps[0] in ("dec", "nop"): cfg["ops"] = f"{ROOT}/build/{b}/arm.ops"
                    if stage in ("decbase", "nopbase"): cfg["replay"] = f"{RAW}/{log.replace('alone', 'aa')}.csv,{exps[0]},aa,k{k},i{INTERVAL}"
                    if stage == "e3base": cfg["replay"] = f"{RAW}/e3.csv,mut,aa,k{k},i{INTERVAL}"
                    sim(b, pair, k, f"{RAW}/{log}.csv", exp=e, n=min(count(n, k), i), seed=seed, **cfg, **kv)
        print(f"{stage}: up to {i} per case done", flush=True)

def main():
    global T_END
    st = sys.argv[1] if len(sys.argv) > 1 else ""; T_END = time.time() + 60 * float(sys.argv[2] if len(sys.argv) > 2 else 9)
    if st == "build":
        build("dmr"); build("dmr_s", SMALL="1"); build("dmr_snz", SMALL="1", DEFS="-DXC_DMR_NOZERO"); build("dmr_s1", SMALL="1", ARM1="-O1"); build("dmr_s0", SMALL="1", ARM1="-O0")
    elif st == "audit":                             # every call a coroutine, compared at every safe point; frames cleared or not
        build("dmr_f", FINE="1"); build("dmr_fa", FINE="1", DEFS="-DXD_AUDIT -DXC_DMR_NOZERO"); build("dmr_faz", FINE="1", DEFS="-DXD_AUDIT")
        for b in ("dmr_fa", "dmr_faz", "dmr_f"):
            for pair in ("am", "aa", "rr"):
                for k in range(6): once(f"{RAW}/audit.txt", f"{b},{pair},{k}", b, pair, k, interval=1)
        print("audit complete")
    elif st == "e1": e1()
    elif st == "e1div":                             # two Arm cores with differently compiled task code
        build("dmr_1", ARM1="-O1"); build("dmr_0", ARM1="-O0")
        for b in ("dmr_1", "dmr_0"):
            for k in range(6):
                once(f"{RAW}/e1_diverse.txt", f"alone,{b},{k}", b, "aa", k, mode=1, alone=1)
                for iv in (1, 4, 1000000): once(f"{RAW}/e1_diverse.txt", f"dmr,{b},{k},{iv}", b, "aa", k, interval=iv)
    elif st == "e1half": e1(flags=(1,), ivs=(1, 4))
    elif st == "calib":
        for b, pair in (("dmr_s", "am"), ("dmr_s", "aa"), ("dmr_s", "rr"), ("dmr_s1", "aa"), ("dmr_s0", "aa"), ("dmr_snz", "aa")):
            for k in ALL7 if pair != "rr" else ALL6: limits(b, pair, k, INTERVAL)
    elif st in CAMPAIGNS: campaign(st)
    else: sys.exit(__doc__)
if __name__ == "__main__": main()

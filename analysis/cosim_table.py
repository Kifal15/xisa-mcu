#!/usr/bin/env python3
"""Finish times (makespans) measured in the co-simulator, for three core pairs.

NAME_am.txt : one M33 + one Hazard3. Migratable coroutine tasks, with all runtime,
              scheduling and migration overheads. Policies: best static assignment
              (perfect knowledge), LAM+ learning speeds online, LAM+ with the
              recorded progress clock.
NAME_aa.txt, NAME_rr.txt : two identical cores running the same tasks as ordinary
              functions with the best static assignment. Same memory model.
"uniform" is the better identical pair, measured. "uniform*" also gives that pair
preemption and migration at no cost: the measured time is scaled by
max(sum/2, longest) / best static, both from its own task times.
"LP" is the bound for the mixed pair from its task times (Lawler-Labetoulle).
"""
import re, sys, glob, os, itertools, statistics as st
from scipy.optimize import linprog

def lp(a, r):
    n = len(a); A = [list(a) + [-1], [-x for x in r] + [-1]]; b = [0, -sum(r)]
    for i in range(n):
        row = [0] * (n + 1); row[i] = a[i] - r[i]; row[n] = -1; A.append(row); b.append(-r[i])
    return linprog([0] * n + [1], A_ub=A, b_ub=b, bounds=[(0, 1)] * n + [(0, None)]).fun

def pair(f):
    if not os.path.exists(f): return None
    t = open(f).read()
    if 'PAIR OK' not in t: sys.exit(f'{f}: run failed')
    v = [int(x) for x in re.findall(r'^pair-task \S+ +(\d+)', t, re.M)]; m, plan = map(int, re.search(r'^pair-static (\d+) planned (\d+)', t, re.M).groups())
    return m, m * max(sum(v) / 2, max(v)) / plan

def mixed(f):
    t = open(f).read()
    if 'ALL OK' not in t or 'MISMATCH' in t: sys.exit(f'{f}: run failed')
    rows = re.findall(r'^task \S+ +arm (\d+) rv (\d+)', t, re.M); d = {k: int(v) for k, v in re.findall(r'^makespan (\w+) (\d+)', t, re.M)}
    d['mig'] = int(re.search(r'^makespan clock \d+ migrations (\d+)', t, re.M)[1]); d['lp'] = lp([int(x) for x, _ in rows], [int(y) for _, y in rows]); return d

COL = [('clock', 'uniform'), ('clock', 'uniform*'), ('static', 'uniform'), ('learn', 'uniform'), ('clock', 'static'), ('clock', 'lp'), ('learn', 'lp')]
def load(d):
    out = {}
    for f in sorted(glob.glob(d + '/*_am.txt')):
        n = os.path.basename(f)[:-7]; aa, rr = pair(f'{d}/{n}_aa.txt'), pair(f'{d}/{n}_rr.txt'); m = mixed(f)
        if not aa: continue
        u = min([aa] + ([rr] if rr else [])); m.update({'aa': aa[0], 'rr': rr[0] if rr else None, 'uniform': u[0], 'uniform*': min(x[1] for x in (aa, rr) if x)}); out[n] = m
    return out

def main():
    d = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), '../results/raw/cosim'); D = load(d)
    print('Finish times in million cycles. A+A, R+R: identical pair, plain functions, best static assignment.\nR+R "-": not simulated, ideal time over 1.5x that of A+A.')
    print(f"{'run':11s}{'A+A':>7s}{'R+R':>7s} |{'static':>7s}{'learn':>7s}{'clock':>7s}{'LP':>7s} mig | clock vs: uniform uniform*  static")
    for n, m in D.items():
        r = f"{m['rr']/1e6:7.3f}" if m['rr'] else '      -'
        print(f"{n:11s}{m['aa']/1e6:7.3f}{r} |" + ''.join(f"{m[k]/1e6:7.3f}" for k in ('static', 'learn', 'clock', 'lp')) + f"{m['mig']:4d} |          " + ''.join(f"{m['clock']/m[k]-1:+8.1%}" for k in ('uniform', 'uniform*', 'static')))
    for g, title in (('mix', 'all six tasks'), ('three', 'any three of the six tasks'), ('int', 'four integer tasks'), ('float', 'two floating-point tasks')):
        G = [m for n, m in D.items() if re.match(g + r'\d', n)]
        if not G: continue
        print(f'\n{title} (n={len(G)}): change in finish time, median [min, max]')
        for a, b in COL:
            v = [m[a] / m[b] - 1 for m in G]; print(f'  {a:6s} vs {b:9s}{st.median(v):+7.1%} [{min(v):+.1%}, {max(v):+.1%}]  sooner in {sum(x < 0 for x in v)}/{len(v)}')
if __name__ == '__main__': main()

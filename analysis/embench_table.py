#!/usr/bin/env python3
"""Embench-IoT programs in the co-simulator: the tables behind results/embench_cosim_table.txt.

Same definitions as cosim_table.py. "uniform" is the better pair of identical cores running ordinary
functions, best static assignment, as measured; "uniform*" gives that pair ideal scheduling at no cost.
"no cost" compares the bound of the mixed pair with uniform* when both use the times of ordinary functions
and neither pays for safe points, planning or migration (as in no_overhead.py).
usage: embench_table.py [logdir] [suffix]     suffix selects other mixed-pair logs, NAME_am<suffix>.txt
"""
import os, re, statistics as st, sys
from cosim_table import lp, pair, mixed
d = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), '../results/raw/embench_cosim')
sfx = sys.argv[2] if len(sys.argv) > 2 else ''
read = lambda f: open(f'{d}/{f}.txt').read() if os.path.exists(f'{d}/{f}.txt') else ''
ptimes = lambda f: {k: int(v) for k, v in re.findall(r'^pair-task (\S+) +(\d+)', read(f), re.M)}
mtimes = lambda f: {k: (int(a), int(r)) for k, a, r in re.findall(r'^task (\S+) +arm (\d+) rv (\d+)', read(f), re.M)}
ideal = lambda t: max(sum(t) / 2, max(t))
med = lambda v: f'{st.median(v):+7.1%} [{min(v):+.1%}, {max(v):+.1%}]'

# --- each program alone -----------------------------------------------------------------------------------
print('Programs alone, ideal memory. Cycles per iteration as ordinary functions; change in time as a migratable\ntask (coroutine, safe points, data at fixed addresses, one IR for both ISAs), no migration.')
print(f"{'program':10s}{'M33':>10s}{'Hazard3':>10s}{'H3/M33':>8s} | task on M33  on Hazard3 | safe points per iteration")
unit, over = {}, []
reps = {i: {k: int(v) for k, v in (x.split(':') for x in read(f'correct{i}_programs').split())} for i in range(1, 5)}
for i in range(1, 5):
    a, r, m = ptimes(f'correct{i}_aa_ideal'), ptimes(f'correct{i}_rr_ideal'), mtimes(f'correct{i}_mixed_ideal')
    pts = {k: int(v) for k, v in re.findall(r'^scan (\S+) +migrations (\d+)', read(f'correct{i}_mixed_ideal'), re.M)}
    for k in a:
        if k in unit: continue
        n = reps[i][k]; unit[k] = (a[k] / n, r[k] / n); o = (m[k][0] / a[k] - 1, m[k][1] / r[k] - 1); over.append(o)
        print(f'{k:10s}{a[k]/n:10,.0f}{r[k]/n:10,.0f}{r[k]/a[k]:8.2f} | {o[0]:+10.1%} {o[1]:+11.1%} | {pts[k]/n:12.0f}')
print(f"{'median':10s}{'':28s} | {st.median(x for x, _ in over):+10.1%} {st.median(x for _, x in over):+11.1%}   largest {max(x for x, _ in over):+.1%} {max(x for _, x in over):+.1%}")
tot = [sum(int(x) for x in re.search(r'^states scanned (\d+) \+ (\d+)', read(f'correct{i}_{v}'), re.M).groups()) for i in range(1, 5) for v in ('mixed', 'mixed_ideal')]
mig = [int(re.search(r'^ALL OK, migrations (\d+)', read(f'correct{i}_{v}'), re.M)[1]) for i in range(1, 5) for v in ('mixed', 'mixed_ideal')]
print(f'Correctness runs: {len(unit)} programs, {sum(mig)} migrations, {sum(tot)} suspended states searched for code addresses, all results correct.')

# --- random workloads --------------------------------------------------------------------------------------
W = [(l.split()[0], [x.split(':')[0] for x in l.split()[1:-1]]) for l in open(f'{d}/mixes.txt')]
print('\nFinish times in million cycles, SRAM bank conflicts on. A+A, R+R: ordinary functions, best static assignment.\nR+R "-": not simulated, ideal time over 1.5x that of A+A.')
print(f"{'run':9s}{'A+A':>7s}{'R+R':>7s} |{'static':>7s}{'clock':>7s}{'LP':>7s} mig |  uniform uniform*  static      LP | no cost | programs")
G = {}
for n, progs in W:
    if not os.path.exists(f'{d}/{n}_am{sfx}.txt') or not read(f'{n}_aa'): continue
    aa, rr, m = pair(f'{d}/{n}_aa.txt'), pair(f'{d}/{n}_rr.txt'), mixed(f'{d}/{n}_am{sfx}.txt')
    a, r = ptimes(f'{n}_aa'), ptimes(f'{n}_rr')
    if not r: k0 = {k: a[k] / unit[k][0] for k in a}; r = {k: k0[k] * unit[k][1] for k in a}
    P = [x for x in (aa, rr) if x]; u, us = min(x[0] for x in P), min(x[1] for x in P)
    priv = [x[0] for x in (pair(f'{d}/private_{n}_aa.txt'), pair(f'{d}/private_{n}_rr.txt')) if x]
    row = dict(uniform=u / m['clock'] - 1, ideal=us / m['clock'] - 1, static=m['static'] / m['clock'] - 1, lp=m['clock'] / m['lp'] - 1,
               free=min(ideal(list(a.values())), ideal(list(r.values()))) / lp([a[k] for k in a], [r[k] for k in a]) - 1,
               scaled={c: min(ideal([c * x for x in a.values()]), ideal(list(r.values()))) / lp([c * a[k] for k in a], [r[k] for k in a]) - 1 for c in (0.8, 0.9, 1.1, 1.2)},
               best=min([u] + priv) / m['clock'] - 1, migs=m['mig'], rvwins=bool(rr) and rr[0] < aa[0])
    G.setdefault(re.match(r'\D+', n)[0], []).append(row)
    print(f"{n:9s}{aa[0]/1e6:7.3f}{f'{rr[0]/1e6:7.3f}' if rr else '      -'} |{m['static']/1e6:7.3f}{m['clock']/1e6:7.3f}{m['lp']/1e6:7.3f}{m['mig']:4d} | {row['uniform']:+8.1%}{row['ideal']:+8.1%}{row['static']:+8.1%}{row['lp']:+8.1%} | {row['free']:+6.1%} | {' '.join(progs)}")
print('Speed-up of the scheduled mixed pair (baseline time / its time - 1); LP: its distance from the optimum.')
for g, rows in G.items():
    print(f'\n{len(rows)} workloads of {g} programs: median [min, max], workloads in which the mixed pair is ahead')
    for k, t in (('static', 'over best static placement, mixed pair'), ('uniform', 'over the better identical pair'), ('ideal', 'over that pair, ideally scheduled'),
                 ('free', 'same, no software cost on either side'), ('best', 'over identical pair, better data placement')):
        v = [x[k] for x in rows]; print(f'  {t:44s}{med(v)}  {sum(x > 0 for x in v)}/{len(v)}')
    v = [x['lp'] for x in rows]; print(f"  {'finish time after the LP bound':44s}{med(v)}"); print(f"  two Hazard3 cores were the better identical pair in {sum(x['rvwins'] for x in rows)} workloads; migrations per run {st.median(x['migs'] for x in rows):.0f} (median)")
    print('  no-cost estimate if every M33 time were wrong by a factor: ' + ', '.join(f"x{c} {st.median(x['scaled'][c] for x in rows):+.1%} ({sum(x['scaled'][c] > 0 for x in rows)}/{len(rows)})" for c in rows[0]['scaled']))

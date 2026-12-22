#!/usr/bin/env python3
"""How much of the mixed pair's result is hardware and how much is software cost?

For every random co-simulated workload, compute the optimal finish time of the
mixed pair if tasks ran as ordinary functions with no runtime at all, and compare
it with the identical pairs under the same ideal conditions. Function times come
from the A+A and R+R logs. Where R+R was not simulated for a workload, Hazard3
times are scaled by repetitions from base_q100_rr.txt, which runs all six tasks.
"""
import os, re, statistics as st, sys
from cosim_table import load, lp
d = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), '../results/raw/cosim')
times = lambda f: [int(x) for x in re.findall(r'^pair-task \S+ +(\d+)', open(f).read(), re.M)]
BASE = [40, 5, 10, 11, 4, 2]; unit = [t / n for t, n in zip(times(f'{d}/base_q100_rr.txt'), BASE)]
reps = {l.split()[0]: [int(x) for x in l.split()[1].split(',')] for l in open(f'{d}/mixes.txt')}
ideal = lambda t: max(sum(t) / 2, max(t)); D = load(d)
for g, title in (('mix', 'all six tasks'), ('three', 'any three'), ('int', 'integer only'), ('float', 'FFT and pipeline only')):
    free, real = [], []
    for n in sorted(reps):
        if not re.match(g + r'\d', n): continue
        a = times(f'{d}/{n}_aa.txt'); rr = f'{d}/{n}_rr.txt'; r = times(rr) if os.path.exists(rr) else [max(50, k * u) for k, u in zip(reps[n], unit)]
        free.append(100 * (min(ideal(a), ideal(r)) / lp(a, r) - 1)); real.append(100 * (D[n]['uniform*'] / D[n]['clock'] - 1))
    print(f'{title:22s} speed-up over ideal identical pair: no software cost {st.median(free):+5.1f}% [{min(free):+.1f}, {max(free):+.1f}] ahead in {sum(x > 0 for x in free)}/{len(free)}   measured {st.median(real):+5.1f}% ahead in {sum(x > 0 for x in real)}/{len(real)}')

#!/usr/bin/env python3
"""Draw the Embench workloads. usage: mixes.py logdir > mixes.txt

Time per iteration comes from the calibration logs (each program alone, as ordinary functions).
Each program gets as many iterations as fit a length drawn uniformly from 0.3-2 M cycles on its
faster core, but at least one: one iteration of nbody takes 3.2 M cycles and is not shortened.
Fixed seed; every workload drawn is run and reported. The last column is "rr" unless even the ideal
time of two Hazard3 cores is over 1.5 times that of two M33 cores.
"""
import random, re, sys
def cost(pair):
    c = {}
    for i in range(1, 5):
        reps = dict((k, int(v)) for k, v in (x.split(':') for x in open(f'{sys.argv[1]}/correct{i}_programs.txt').read().split()))
        for n, t in re.findall(r'^pair-task (\S+) +(\d+)', open(f'{sys.argv[1]}/correct{i}_{pair}.txt').read(), re.M): c.setdefault(n, int(t) / reps[n])
    return c
A, V = cost('aa'), cost('rr'); names = sorted(A); assert len(names) == 19 and names == sorted(V)
r = random.Random(2350); ideal = lambda t: max(sum(t) / 2, max(t))
def draw(name, k):
    s = r.sample(names, k); n = [max(1, round(r.uniform(.3e6, 2e6) / min(A[p], V[p]))) for p in s]
    a, v = ([m * T[p] for m, p in zip(n, s)] for T in (A, V))
    print(name, ' '.join(f'{p}:{m}' for p, m in zip(s, n)), 'rr' if ideal(v) < 1.5 * ideal(a) else '-')
for i in range(20): draw(f'six{i:02d}', 6)
for i in range(10): draw(f'three{i:02d}', 3)

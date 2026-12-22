#!/usr/bin/env python3
"""Check the firmware's integer planner (xs_split in coro/xsched.h), compiled
natively, against an exact linear-programme solver on random workloads."""
import ctypes, pathlib, random, subprocess, tempfile, statistics as st
from cosim_table import lp
R = pathlib.Path(__file__).resolve().parent.parent
src = '#define xisa_fence() ((void)0)\n#include <stdint.h>\n#define XISA_H\n' + (R / 'coro/xsched.h').read_text().replace('#include "../shared/xisa.h"', '') + \
      '\nuint32_t go(uint32_t n,const uint32_t*a,const uint32_t*r,uint32_t*x){return xs_split(n,a,r,x);}\n'
d = tempfile.mkdtemp(); p = pathlib.Path(d) / 's.c'; p.write_text(src)
subprocess.run(['cc', '-O2', '-shared', '-fPIC', '-Wno-unused-function', str(p), '-o', d + '/s.so'], check=True)
f = ctypes.CDLL(d + '/s.so').go; f.restype = ctypes.c_uint32; rnd = random.Random(1); gap = []; worst_x = 0
for _ in range(10000):
    n = rnd.randint(2, 8); a = [rnd.randint(500, 32000) for _ in range(n)]; r = [min(32767, max(300, int(v * rnd.choice([rnd.uniform(.5, 1.2), rnd.uniform(1, 9)])))) for v in a]
    A = (ctypes.c_uint32 * n)(*a); Q = (ctypes.c_uint32 * n)(*r); X = (ctypes.c_uint32 * n)(); C = f(n, A, Q, X); x = [v / 32768 for v in X]
    real = max(sum(i * j for i, j in zip(x, a)), sum((1 - i) * j for i, j in zip(x, r)), max(i * j + (1 - i) * k for i, j, k in zip(x, a, r)))
    gap.append(real / lp(a, r) - 1)
print(f'10000 workloads of 2-8 tasks: planner finishes later than the exact optimum by mean {st.mean(gap):.3%}, max {max(gap):.3%}, min {min(gap):.4%}')

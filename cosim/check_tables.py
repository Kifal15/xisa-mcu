#!/usr/bin/env python3
"""Redundant execution: no single-bit error may turn one valid code pointer into another one.

xd_code() accepts two unequal words if they are the entry points of the same resume function in
the two images. If those two addresses differed in one bit only, one flipped bit would make the
words equal (or make equal data look like a code pointer) and pass the comparison. The same
holds for data pointers, where a static assertion on XD_D in coro/xdmr.h excludes it.
usage: check_tables.py BUILD_DIR"""
import struct, subprocess, sys
d = sys.argv[1]; n = int(open(f'{d}/frames.txt').read().split()[0])
def table(k):
    nm = 'arm-none-eabi-nm' if k[0] == 'a' else 'riscv64-unknown-elf-nm'
    at = next(int(l.split()[0], 16) for l in subprocess.check_output([nm, f'{d}/{k}.elf'], text=True).splitlines() if l.split()[-1] == 'xc_fn_table')
    return struct.unpack_from(f'<{n}I', open(f'{d}/{k}.bin', 'rb').read(), at - (0x20000000 if k[1] == '0' else 0x20060000))
T = {k: table(k) for k in ('a0', 'a1', 'r0', 'r1')}; dist = lambda x, y: bin(x ^ y).count('1')
low = min(dist(x, y) for p, q in (('a0', 'r1'), ('a0', 'a1'), ('r0', 'r1')) for x, y in zip(T[p], T[q]))
if any(len(set(t)) < n for t in T.values()): sys.exit('two functions share an entry point')       # else a wrong index could match
if low < 2: sys.exit(f'entry points of one function only {low} bit apart in the two images: link one image at another address')
print(f'entry points of the same function are at least {low} bits apart in the two images')

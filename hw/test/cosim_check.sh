#!/usr/bin/env bash
# The kit runs all 26 random workloads from one pair of images whose repetition table is
# changed after loading. This checks in the co-simulator that such an image behaves like
# the one built for that workload alone: run it and compare with the published log.
# usage: XCOSIM=... cosim_check.sh NAME_PAIR ...      for example three0_am int0_aa
set -euo pipefail
cd "$(dirname "$0")/../.."; X=${XCOSIM:-cosim/xcosim}; B=build/hw/check; mkdir -p $B
[ -f $B/arm.elf ] || env OUT=../$B LONG=1 COARSE=1 PAIR=1 RVBASE=0x20060000 REPS=40,5,10,11,4,2 DEFS="-DFW_SCHED_ONLY -DFW_ONEPASS -DXC_REPS_RUNTIME" bash cosim/build.sh > $B/log.txt 2>&1
for t in "$@"; do n=${t%_*}; p=${t##*_}; i=arm; j=rv; [ $p = am ] || { i=${p}0; j=${p}1; }
  python3 - $B build/hw/$n.patch $i $j <<'P'
import subprocess, struct, sys
b, pf, *imgs = sys.argv[1:]
for k, m in enumerate(imgs):
    base = 0x20060000 if k else 0x20000000; d = bytearray(open(f'{b}/{m}.bin', 'rb').read()); nm = 'riscv64-unknown-elf-nm' if m[0] == 'r' else 'arm-none-eabi-nm'
    syms = [l.split() for l in subprocess.check_output([nm, f'{b}/{m}.elf'], text=True).splitlines()]
    for l in open(pf):
        s, *v = l.split()
        for a in [int(x[0], 16) - base for x in syms if x[2] == s]:
            if 0 <= a < len(d):
                for q, w in enumerate(v): struct.pack_into('<I', d, a + 4 * q, int(w, 0))
    open(f'{b}/{k}.bin', 'wb').write(d)
P
  $X $p $B/0.bin $B/1.bin 0x20060000 900000000 --banks > $B/$t.txt 2>&1 || true
  python3 - $t $B/$t.txt results/raw/cosim/$t.txt <<'P'
import re, sys
t, a, b = sys.argv[1], open(sys.argv[2]).read(), open(sys.argv[3]).read(); ok = ('ALL OK' in a or 'PAIR OK' in a) and 'MISMATCH' not in a
f = lambda s: {k: int(v) for k, v in re.findall(r'^((?:makespan|pair-static|cosim \w+:)(?: static| learn| clock)?) (\d+)', s, re.M)}
A, B = f(a), f(b); print(f'{t:12s}', 'results ok' if ok else 'RUN FAILED', ' '.join(f'{k.replace("makespan ", "")} {A[k] / B[k] - 1:+.2%}' for k in B if k in A)); sys.exit(not ok)
P
done

#!/usr/bin/env python3
"""Check that both images agree on every shared variable and constant: same address, same bytes."""
import subprocess, sys, tempfile, os
def nm(tool, f): return {l.split()[2]: int(l.split()[0], 16) for l in subprocess.check_output([tool, f], text=True).splitlines() if len(l.split()) == 3}
a, r = nm('arm-none-eabi-nm', sys.argv[1]), nm('riscv64-unknown-elf-nm', sys.argv[2])
S = lambda t: {k: v for k, v in t.items() if a['__xs_start'] <= v < a['__xs_end'] and k[0] != '$'}
def raw(tool, f):
    with tempfile.TemporaryDirectory() as d: o = os.path.join(d, 'o'); subprocess.check_call([tool, '-O', 'binary', '-j', '.xs', f, o]); return open(o, 'rb').read()
A, R = S(a), S(r); da, dr = raw('arm-none-eabi-objcopy', sys.argv[1]), raw('riscv64-unknown-elf-objcopy', sys.argv[2])
ok = A == R and da == dr and len(A) > 0
print(f"{len(A)} symbols at the same address, {len(da)} bytes of initialised data identical, region ends at {a['__xs_end']:#x}" if ok else
      f"MISMATCH: {[k for k in set(A) | set(R) if A.get(k) != R.get(k)][:10]}, contents equal: {da == dr}")
sys.exit(not ok)

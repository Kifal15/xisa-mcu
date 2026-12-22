#!/usr/bin/env python3
"""Verify that both images agree on everything a frame may point to."""
import subprocess, sys
def syms(elf, nm):
    d = {}
    for l in subprocess.check_output([nm, "-S", elf], text=True).splitlines():
        p = l.split()
        if len(p) == 4 and 0x10080000 <= int(p[0], 16) < 0x10090000: d[p[3]] = (p[0], p[1])
    return d
def sect(elf, od):
    out = "/tmp/xsh.bin"; subprocess.check_call([od, "-O", "binary", "-j", ".xshared", elf, out]); return open(out, "rb").read()
a, r = syms(sys.argv[1], "arm-none-eabi-nm"), syms(sys.argv[2], "riscv64-unknown-elf-nm")
assert a and a == r, f"module data placed differently: {set(a.items()) ^ set(r.items())}"
assert sect(sys.argv[1], "arm-none-eabi-objcopy") == sect(sys.argv[2], "riscv64-unknown-elf-objcopy"), "contents differ"
print(f"xcheck: {len(a)} module constants at identical addresses with identical contents")

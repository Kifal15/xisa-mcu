#!/usr/bin/env python3
"""List the instructions of the Arm images by kind, for the decoder-error experiment (exp=dec in inject.hpp).

usage: opclass.py DIR      reads DIR/a0.elf and DIR/a1.elf, writes DIR/arm.ops: "core offset size word kind"
The kind is the mnemonic, its width and the shape of its operands, e.g. "ldr.w/4 R,[R,#]": the
instructions that a decoder tells apart from others before it looks at register numbers and constants."""
import re, subprocess, sys
CC = "eq ne cs cc mi pl vs vc hi ls ge lt gt le".split(); INV = {a: b for i in range(0, 14, 2) for a, b in ((CC[i], CC[i + 1]), (CC[i + 1], CC[i]))}
def kind(m, ops, size, cond):
    if cond:                                            # inside an IT block the suffix is not part of the encoding
        head, dot, tail = m.partition(".")
        for c in (cond, INV[cond]):
            if head.endswith(c): head = head[:-2]; break
        m = head + dot + tail
    if re.fullmatch(r"b(%s)(\.[nw])?" % "|".join(CC), m): m = "bcc" + m[3:]
    if m.startswith("it"): m, ops = "it", ""
    s = re.sub(r"[;@<].*", "", ops)
    s = re.sub(r"\{[^}]*\}", "{}", s); s = re.sub(r"#-?[0-9a-fx.e+-]+", "#", s)
    s = re.sub(r"\b(r\d+|sp|lr|pc|ip|fp|sl|sb)\b", "R", s); s = re.sub(r"\bs\d+\b", "S", s); s = re.sub(r"\bd\d+\b", "D", s)
    s = re.sub(r"\b[0-9a-f]{8}\b", "L", s)
    return re.sub(r"\s+", "", f"{m}/{size}_{s}")
out = []
for core in (0, 1):
    elf = f"{sys.argv[1]}/a{core}.elf"; left, cond = 0, None
    for l in subprocess.run(["arm-none-eabi-objdump", "-d", "-j", ".text", elf], capture_output=True, text=True, check=True).stdout.splitlines():
        m = re.match(r"\s*([0-9a-f]+):\t([0-9a-f]{4}(?: [0-9a-f]{4})?)\s*\t(\S+)\s*(.*)", l)
        if not m or m[3].startswith("."): continue      # literal pools are data
        size = 4 if " " in m[2] else 2; word = m[2].replace(" ", "")
        out.append(f"{core} {int(m[1], 16) & 0x1FFFF if core == 0 else int(m[1], 16) - 0x20060000:x} {size} {word} {kind(m[3], m[4], size, cond if left else None)}")
        left = max(0, left - 1)
        if re.fullmatch(r"it[te]*", m[3]): left, cond = len(m[3]) - 1, m[4].split()[0]
open(f"{sys.argv[1]}/arm.ops", "w").write("\n".join(out) + "\n")

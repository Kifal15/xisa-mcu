#!/usr/bin/env python3
"""Give the data of one Embench source file an address that both ISAs agree on.

usage: share.py file.ll outprefix program tag      writes outprefix{arm,rv}.ll

The file has been compiled to IR once, so sizes and contents of its data are already fixed.
This script makes every variable and constant an external symbol, which stops the later per-ISA
optimisation from changing, splitting or removing it, and puts it in .xsro/.xsdata/.xsbss.<program>,
which the linker script places at the same address in both images. Tables of function addresses
differ between the images; they stay private to each image, which is only allowed for constants.
A variable that starts out holding a function address is an error.
"""
import re, sys
TARGETS = {     # as in coro/retarget.py
    'arm': ('e-m:e-p:32:32-Fi8-i64:64-v128:64:128-a:0:32-n32-S64', 'thumbv8m.main-none-unknown-eabihf'),
    'rv':  ('e-m:e-p:32:32-i64:64-n32-S128', 'riscv32-none-unknown-elf'),
}
def retarget(src, layout, triple):
    """Same steps as coro/retarget.py: no front-end target attributes or flags, new data layout and triple."""
    src = re.sub(r' "(target-cpu|target-features|tune-cpu|target-abi)"="[^"]*"', '', src)
    flags = dict(re.findall(r'^(!\d+) = (!\{i32 \d+, !"[^"]+".*\})$', src, re.M)); drop = {k for k, v in flags.items() if 'wchar_size' not in v}
    src = re.sub(r'^!llvm\.module\.flags = !\{(.*)\}$', lambda m: '!llvm.module.flags = !{' + ', '.join(x for x in m[1].split(', ') if x not in drop) + '}', src, flags=re.M)
    src = re.sub(r'^target datalayout = .*$', f'target datalayout = "{layout}"', src, flags=re.M)
    return re.sub(r'^target triple = .*$', f'target triple = "{triple}"', src, flags=re.M)
src, name, tag = open(sys.argv[1]).read(), sys.argv[3], sys.argv[4]
funcs = set(re.findall(r'^(?:define|declare) [^\n]*?(@[\w.$]+)\(', src, re.M))
names, local, size = {}, [], {'ro': 0, 'data': 0, 'bss': 0}
def place(m):
    line, sym = m[0], m[1]
    g = re.match(r'(@[\w.$]+) = (.*?)\b(constant|global) (.*?)(?:, align (\d+))?$', line)
    attrs, kind, body, align = g[2], g[3], g[4], int(g[5] or 4)
    if 'external' in attrs: return line                 # defined in another file of the program
    assert 'section' not in body, line[:90]
    if funcs & set(re.findall(r'@[\w.$]+', body)):
        assert kind == 'constant', f'{name}: variable holds a function address: {line[:90]}'
        local.append(sym); return line + ('' if 'section' in line else '')
    static = 'internal' in attrs or 'private' in attrs
    new = names[sym] = f'@emb_{name}_s{tag}_' + re.sub(r'\W', '_', sym[1:]) if static else sym
    aggregate = body.lstrip()[0] in '[<{%'
    sec = 'ro' if kind == 'constant' else 'bss' if re.search(r'(zeroinitializer|\b0|0\.0+e\+00|null)$', body) else 'data'
    size[sec] += 1
    return f'{new} = dso_local {kind} {body}, section ".xs{sec}.{name}", align {max(align, 4) if aggregate else align}'
src = re.sub(r'^(@[\w.$]+) = [^\n]*\b(?:constant|global) [^\n]*$', place, src, flags=re.M)
if names: src = re.sub(r'@[\w.$]+', lambda m: names.get(m[0], m[0]), src)
for s in local: src = re.sub(rf'^({re.escape(s)} = [^\n]*?)(, align \d+)$', rf'\1, section ".rodata.local"\2', src, flags=re.M)
for isa, triple in ('arm', TARGETS['arm']), ('rv', TARGETS['rv']): open(sys.argv[2] + isa + '.ll', 'w').write(retarget(src, *triple))
print(f"{name} file {tag}: {size['ro']} constants, {size['data']} initialised, {size['bss']} zero variables shared; per image: {' '.join(local) or 'none'}")

#!/usr/bin/env python3
"""Turn payload ELF files into the C tables of hw/host/runs.h.

usage: pack.py OUT.c KIT RUN...
RUN = name:core0.elf[:core1.elf[:patches.txt]]     (core1 may be empty; "name" is the log file name)

Workloads differ only in the repetition table xc_reps and the reference results xc_ref,
so one pair of images serves all of them: a patch file holds "symbol v0 v1 ..." lines,
applied to every copy of that symbol in either image.
"""
import binascii, struct, subprocess, sys

def load(elf):
    d = open(elf, 'rb').read(); assert d[:4] == b'\x7fELF' and d[4] == 1, elf
    machine, = struct.unpack_from('<H', d, 18); phoff, = struct.unpack_from('<I', d, 28); n, = struct.unpack_from('<H', d, 44); segs = []
    for i in range(n):
        t, off, va, pa, fsz, msz, fl, al = struct.unpack_from('<8I', d, phoff + 32 * i)
        if t == 1 and fsz: assert va % 4 == 0 and va == pa; segs.append((va, d[off:off + fsz] + b'\0' * (-fsz % 4)))
    syms = [l.split() for l in subprocess.check_output(['arm-none-eabi-nm' if machine == 40 else 'riscv64-unknown-elf-nm', elf], text=True).splitlines()]
    syms = [(s[2], int(s[0], 16)) for s in syms if len(s) == 3]; sym = dict(syms)
    return dict(riscv=machine == 243, segs=segs, syms=syms, base=sym['_start'] & ~1, sp=sym['__stack_top'])

images, blobs, out, table = {}, {}, [], []
def image(elf, drop=()):
    key = (elf, tuple(drop))
    if key not in images:
        m = load(elf); name = f'img{len(images)}'; rows = []
        for va, b in m['segs']:
            if va in drop: continue
            if b not in blobs:
                blobs[b] = f'blob{len(blobs)}'; w = struct.unpack(f'<{len(b) // 4}I', b)
                out.append(f'static const uint32_t {blobs[b]}[{len(w)}] = {{' + ','.join(f'0x{x:x}' for x in w) + '};')
            rows.append(f'{{0x{va:x}u, {len(b) // 4}, {blobs[b]}}}')
        out.append(f'static const seg_t {name}_seg[] = {{{", ".join(rows)}}};\nstatic const img_t {name} = {{0x{m["base"]:x}u, 0x{m["sp"]:x}u, {len(rows)}, {name}_seg, {int(m["riscv"])}}};')
        images[key] = (name, m)
    return images[key]

def inside(m, a, words): return any(va <= a and a + 4 * words <= va + len(b) for va, b in m['segs'])
kit = sys.argv[2]
for k, r in enumerate(sys.argv[3:]):
    name, e0, e1, pf = (r.split(':') + ['', '', ''])[:4]; n0, m0 = image(e0); ms = [m0]; n1 = None
    if e1:                                                      # .xshared is in both images, at one address with one content: copy it once
        m1 = load(e1); same = [va for va, b in m1['segs'] if (va, b) in m0['segs']]; n1, m1 = image(e1, same); ms.append(m1)
        span = [(va, va + len(b)) for va, b in m0['segs']] + [(va, va + len(b)) for va, b in m1['segs'] if va not in same]
        span.sort(); assert all(a[1] <= b[0] for a, b in zip(span, span[1:])), f'{name}: images overlap'
        assert not any(a < 0x20060000 and b > 0x20020000 for a, b in span), f'{name}: image in the host or shared area'
    pn, cnt = '0', 0
    if pf:
        patch = {}
        for l in open(pf):
            s, *v = l.split(); hits = [a for m in ms for n, a in m['syms'] if n == s and inside(m, a, len(v))]; assert hits, f'{name}: no symbol {s}'
            for a in hits:
                for i, x in enumerate(v): patch[a + 4 * i] = int(x, 0)
        pn, cnt = f'patch{k}', len(patch); out.append(f'static const patch_t {pn}[] = {{' + ', '.join(f'{{0x{a:x}u, 0x{v:x}u}}' for a, v in sorted(patch.items())) + '};')
    table.append(f'    {{"{name}", {{&{n0}, {"&" + n1 if n1 else "0"}}}, {pn}, {cnt}}},')
body = '#include "runs.h"\n' + '\n'.join(out) + '\nconst run_t runs[] = {\n' + '\n'.join(table) + f'\n}};\nconst uint32_t nruns = {len(table)};\nconst char kit_name[] = "{kit}";\n'
open(sys.argv[1], 'w').write(body + f'const uint32_t build_id = 0x{binascii.crc32(body.encode()):08x}u;\n')
print(f'{kit}: {len(table)} runs, {sum(len(b) for b in blobs)} bytes of images')

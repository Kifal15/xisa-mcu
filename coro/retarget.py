#!/usr/bin/env python3
"""Turn one LLVM IR module into per-ISA inputs with identical coroutine frames.

usage: retarget.py tasks.ll out_arm.ll out_rv.ll

The coroutine passes have already run, so frame offsets are constants in the
IR. This script only (1) swaps triple/datalayout and drops front-end target
attributes, (2) numbers every coroutine resume function and attaches the number
as prefix data (frames free themselves when they finish, so the destroy pointer is
not stored), (3) emits the index -> address table, and (4) puts
module constants in section .xshared so both images can place them at one address.
"""
import re, sys
TARGETS = {
    "arm": ("e-m:e-p:32:32-Fi8-i64:64-v128:64:128-a:0:32-n32-S64", "thumbv8m.main-none-unknown-eabihf"),
    "rv":  ("e-m:e-p:32:32-i64:64-n32-S128", "riscv32-none-unknown-elf"),
}
src = open(sys.argv[1]).read()
src = re.sub(r' "(target-cpu|target-features|tune-cpu|target-abi)"="[^"]*"', "", src)
# drop target-specific module flags, keep wchar_size
flags = dict(re.findall(r'^(!\d+) = (!\{i32 \d+, !"[^"]+".*\})$', src, re.M))
drop = {k for k, v in flags.items() if "wchar_size" not in v}
src = re.sub(r"^!llvm\.module\.flags = !\{(.*)\}$",
             lambda m: "!llvm.module.flags = !{" + ", ".join(x for x in m[1].split(", ") if x not in drop) + "}", src, flags=re.M)
# HOT functions (module-internal, noinline) had to stay calls until the coroutines
# were split, so that their arguments are loaded from the frame once. From here on
# the back-ends may inline them.
hot = re.findall(r"^define internal [^\n]*?(@[\w.$]+)\([^\n]* #(\d+) [^\n]*\{$", src, re.M)
late = set()
for n, body in re.findall(r"^attributes #(\d+) = \{(.*)\}$", src, re.M):
    if re.search(r"\bnoinline\b", body) and any(g == n for _, g in hot):
        assert not re.search(rf"^define (?!internal)[^\n]* #{n} ", src, re.M), "attribute group shared with an external function"
        late.add(n)
src = re.sub(r"^(attributes #(\d+) = \{)(.*\})$", lambda m: m[1] + (re.sub(r"\bnoinline\b", "inlinehint", m[3]) if m[2] in late else m[3]), src, flags=re.M)
# xc_never() told CoroSplit that a suspension may return; at run time it never does.
src, n = re.subn(r"^  (%[\w.]+) = (?:tail )?call [^\n]*@xc_never\(\)[^\n]*$", r"  \1 = and i1 false, false", src, flags=re.M)
assert n, "no suspension found"
src, n = re.subn(r"^  store ptr @[\w.$]+\.(?:destroy|cleanup), [^\n]*\n", "", src, flags=re.M)
src = re.sub(r"^define internal [^\n]*@[\w.$]+\.(?:destroy|cleanup)\([^\n]*\{\n.*?^\}\n", "", src, flags=re.M | re.S)
assert n and not re.search(r"@[\w.$]+\.(?:destroy|cleanup)\b", src), "destroy functions are still in use"
fns = []
def number(m):
    line, name = m[0], m[1]
    fns.append(name)
    i = len(fns) - 1
    # attributes order: ... #N [section] align A [gc] prefix ... {
    head = re.sub(r" align \d+(?= \{$)", "", line)
    assert head.endswith(" {")
    return head[:-2] + f" align 4 prefix i32 {i} {{"
src = re.sub(r"^define [^\n]*?(@[\w.$]+\.resume)\([^\n]*\{$", number, src, flags=re.M)
table = f"@xc_fn_table = dso_local local_unnamed_addr constant [{len(fns)} x ptr] [" + ", ".join("ptr " + f for f in fns) + "], align 4"
src, n = re.subn(r"^@xc_fn_table = external [^\n]*$", table, src, flags=re.M)
assert n == 1, "xc_fn_table declaration not found"
def share(m):
    line = m[0]
    if "external" in line or "@xc_fn_table" in line: return line
    assert " constant " in line, "mutable module globals are not supported: " + line[:80]
    line = re.sub(r"\bprivate\b|\binternal\b", "internal", line)
    return re.sub(r", align (\d+)", r', section ".xshared", align \1', line, count=1)
src = re.sub(r"^@[^\n]+ = [^\n]*(?:constant|global) [^\n]*$", share, src, flags=re.M)
for (dl, tt), out in zip((TARGETS["arm"], TARGETS["rv"]), sys.argv[2:4]):
    t = re.sub(r'^target datalayout = .*$', f'target datalayout = "{dl}"', src, flags=re.M)
    t = re.sub(r'^target triple = .*$', f'target triple = "{tt}"', t, flags=re.M)
    open(out, "w").write(t)
print(f"{len(fns)} coroutine entry points numbered; frames:",
      ", ".join(sorted(set(re.findall(r"dereferenceable\((\d+)\)[^\n]*\) (?:local_unnamed_addr )?#\d+ align 4 prefix", src)), key=int)), "bytes")

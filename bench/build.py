#!/usr/bin/env python3
"""Build Embench-IoT 1.0 for the three measurement targets.

Targets:
  h3tb        Hazard3 RTL testbench (RP2350 configuration), RV32 image @0x80000000
  h3tb_imac   as h3tb but plain RV32IMAC (validation / ablation)
  picoem_rv_imac  picoem RP2350 emulator, Hazard3 core, RV32IMAC (validation)
  picoem_arm  picoem RP2350 emulator, Cortex-M33 core,       Thumb-2 image @0x20000000

Both ISAs use GCC 13 at -O2 with the same Embench sources and the same
board support (bench/common). Code and data run from SRAM on all targets.
"""
import os, subprocess, sys, glob, json, pathlib

ROOT = pathlib.Path(__file__).resolve().parent
EMB = pathlib.Path(os.environ.get("EMBENCH", ROOT.parent / "third_party" / "embench-iot"))
OUT = ROOT / "out"

RV_ARCH = "rv32imac_zicsr_zifencei_zba_zbb_zbs_zbkb"   # RP2350 Hazard3 minus Zcb/Zcmp (GCC 13)
COMMON = ["-O2", "-ffunction-sections", "-fdata-sections", "-g0",
          "-DCPU_MHZ=1", "-DWARMUP_HEAT=1", "-Wno-implicit-int", "-Wno-implicit-function-declaration",
          "-Wno-int-conversion", "-Wno-incompatible-pointer-types"]

TARGETS = {
    "h3tb": dict(cc="riscv64-unknown-elf-gcc", oc="riscv64-unknown-elf-objcopy",
                 flags=[f"-march={RV_ARCH}", "-mabi=ilp32", "--specs=picolibc.specs", "-DPLAT_H3TB"],
                 crt="crt0_rv.S", ld="h3tb.ld"),
    # Plain RV32IMAC builds: same binary on RTL and on picoem's Hazard3 model, used to
    # validate picoem's timing methodology (picoem's Hazard3 has no Zb* support) and as
    # a bit-manipulation ablation.
    "h3tb_imac": dict(cc="riscv64-unknown-elf-gcc", oc="riscv64-unknown-elf-objcopy",
                 flags=["-march=rv32imac_zicsr", "-mabi=ilp32", "--specs=picolibc.specs", "-DPLAT_H3TB"],
                 crt="crt0_rv.S", ld="h3tb.ld"),
    "picoem_rv_imac": dict(cc="riscv64-unknown-elf-gcc", oc="riscv64-unknown-elf-objcopy",
                 flags=["-march=rv32imac_zicsr", "-mabi=ilp32", "--specs=picolibc.specs", "-DPLAT_PICOEM_RV"],
                 crt="crt0_rv.S", ld="picoem.ld"),
    "picoem_arm": dict(cc="arm-none-eabi-gcc", oc="arm-none-eabi-objcopy",
                 flags=["-mcpu=cortex-m33", "-mthumb", "-mfloat-abi=softfp", "-mfpu=fpv5-sp-d16",
                        "--specs=nano.specs", "-DPLAT_PICOEM_ARM"],
                 crt="crt0_arm.S", ld="picoem.ld"),
}

def benchmarks():
    return sorted(p.name for p in (EMB / "src").iterdir() if p.is_dir())

def build(target, bench):
    t = TARGETS[target]
    od = OUT / target; od.mkdir(parents=True, exist_ok=True)
    elf, binf = od / f"{bench}.elf", od / f"{bench}.bin"
    srcs = sorted(glob.glob(str(EMB / "src" / bench / "*.c")))
    srcs += [str(EMB / "support" / "main.c"), str(EMB / "support" / "beebsc.c"),
             str(ROOT / "common" / "board.c"), str(ROOT / "common" / t["crt"])]
    cmd = [t["cc"], *t["flags"], *COMMON, "-I", str(EMB / "support"), "-I", str(ROOT / "common"),
           "-nostartfiles", "-Wl,--gc-sections", "-T", str(ROOT / "ld" / t["ld"]),
           *srcs, "-o", str(elf), "-lm", "-lc", "-lgcc"]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode:
        return False, r.stderr[-1500:]
    subprocess.run([t["oc"], "-O", "binary", str(elf), str(binf)], check=True)
    return True, ""

COREMARK = pathlib.Path(os.environ.get("COREMARK", ROOT.parent / "third_party" / "coremark"))
CM_FLAGS = ["-O3", "-funroll-all-loops", "--param", "max-inline-insns-auto=200", "-finline-limit=10000",
            "-fno-code-hoisting", "-fno-if-conversion2", "-DITERATIONS=10", "-DPERFORMANCE_RUN=1", "-g0"]

def build_coremark(target):
    t = TARGETS[target]
    od = OUT / target; od.mkdir(parents=True, exist_ok=True)
    elf, binf = od / "coremark.elf", od / "coremark.bin"
    srcs = [str(COREMARK / f) for f in ("core_list_join.c", "core_main.c", "core_matrix.c", "core_state.c", "core_util.c")]
    srcs += [str(ROOT / "coremark" / "core_portme.c"), str(ROOT / "common" / "board.c"), str(ROOT / "common" / t["crt"])]
    extra = ["-mbranch-cost=1"] if "riscv" in t["cc"] else []
    cmd = [t["cc"], *t["flags"], *extra, *CM_FLAGS, '-DFLAGS_STR="xisa"', "-I", str(ROOT / "coremark"), "-I", str(COREMARK),
           "-I", str(EMB / "support"), "-I", str(ROOT / "common"), "-nostartfiles", "-Wl,--gc-sections",
           "-T", str(ROOT / "ld" / t["ld"]), *srcs, "-o", str(elf), "-lc", "-lgcc"]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode:
        return False, r.stderr[-2000:]
    subprocess.run([t["oc"], "-O", "binary", str(elf), str(binf)], check=True)
    return True, ""

if __name__ == "__main__":
    targets = sys.argv[1:] or list(TARGETS)
    status = {}
    for tg in targets:
        for b in benchmarks():
            ok, err = build(tg, b)
            status[f"{tg}/{b}"] = ok
            print(f"{'OK ' if ok else 'ERR'} {tg:11s} {b}")
            if not ok: print(err)
        if COREMARK.exists():
            ok, err = build_coremark(tg)
            print(f"{'OK ' if ok else 'ERR'} {tg:11s} coremark")
            if not ok: print(err)
    (OUT / "build_status.json").write_text(json.dumps(status, indent=1))

# XISA-MCU: Live Cross-ISA Task Migration on a Single Microcontroller

Research project exploring **concurrent mixed-ISA execution** on the Raspberry Pi
**RP2350**, which can run one Arm Cortex-M33 core and one RISC-V Hazard3 core at
the same time over shared SRAM.

**Goal:** a firmware runtime that profiles tasks, places each one on the ISA that
suits it best, and **live-migrates running tasks between Arm and RISC-V**
while still meeting real-time deadlines.

## Status

| Milestone | State |
|---|---|
| M1. Both ISAs boot side by side (simulation) | ✅ done |
| M1b. Cross-ISA shared-memory ring + zero-copy offload | ✅ done |
| M1c. Same on real Pico 2 hardware | ⏳ waiting for board |
| M2. Per-ISA profiling: Embench-IoT 1.0 + CoreMark, Hazard3 RTL (cycle-exact) + M33 model | ✅ done |
| M3. Cooperative cross-ISA scheduler (XRT) | ✅ done |
| M4. Live migration at safe points, bit-exact across ISAs | ✅ done (Renode) |
| M5a. Migration cost + trace-driven scheduling study | ✅ done (simulation) |
| M5b. Hardware validation, energy, online policy robustness | ⏳ |

**Key results so far** (details and caveats in [results/README.md](results/README.md)):
- Hazard3 RTL setup reproduces the published RP2350 CoreMark score (4.175 vs 4.15 CoreMark/MHz).
- ISA affinity is strongly task-dependent: 7.9x in favour of the M33 on float code (`minver`), up to 1.9x in favour of Hazard3 on control/integer code (`statemate`).
- Live migration between Arm and RISC-V is bit-exact (including float state) and costs 84 cycles on Hazard3 (RTL) / ~37 cycles on M33 (model), with zero data copied.
- With measured costs, migration-based scheduling beats the best static assignment by 9.4% (4.3–15.3% across a ±25% M33 model-error band).

## Layout

```
sim/        Renode model of an RP2350-like mixed-ISA chip + run script
shared/     ISA-neutral code used by both images: ring, XRT runtime, tasks
arm/        Cortex-M33 image (startup, linker script, coordinator)
riscv/      RISC-V image (startup, linker script, scheduler loop)
bench/      Embench-IoT/CoreMark harness for Hazard3 RTL and the M33 model
tests/      migration-cost micro-benchmarks, host reference
analysis/   trace-driven scheduling study
tools/      Hazard3 RTL testbench setup, picoem runner + patch
results/    data, raw logs and the results write-up
docs/       roadmap and research notes
```

## Memory map

| Region | Address | Owner |
|---|---|---|
| Arm image (flash/XIP) | `0x10000000` | Cortex-M33 |
| RISC-V image (flash/XIP) | `0x10040000` | Hazard3 |
| Arm RAM + stack | `0x20000000`–`0x2003FFFF` | Cortex-M33 |
| RISC-V RAM + stack | `0x20040000`–`0x2005FFFF` | Hazard3 |
| Shared region (XRT control + task data) | `0x20060000`–`0x20081FFF` | both |

## How migration works (XRT)

Tasks are sequences of bounded steps; the boundary between steps is a
**migration safe point**. All live state sits in an ISA-neutral context in
shared SRAM, and buffers are referenced by physical address (identical for
both cores), so migrating moves no data. Only the owner writes a task; to
migrate it publishes the context (fence), sets `owner := target` (fence) and
marks it `READY`. The other core's scheduler picks it up. No cross-ISA atomics
are required. See `shared/xrt.h` and `shared/xrt.c`.

## Reproduce

Requirements: `make`, GCC for both ISAs (`gcc-arm-none-eabi`,
`gcc-riscv64-unknown-elf`, `picolibc-riscv64-unknown-elf`,
`libnewlib-arm-none-eabi`), [Renode](https://renode.io) 1.15+, Verilator 5,
clang++, Rust (cargo), Python 3.

```bash
bash scripts/fetch_third_party.sh            # Embench-IoT 1.0 + CoreMark
make && RENODE=/path/to/renode bash scripts/run_sim.sh   # mixed-ISA migration demo

bash tools/hazard3/setup.sh                  # Hazard3 RTL testbench -> tools/hazard3/tb-rp2350
bash tools/picoem/setup.sh                   # M33 model runner      -> tools/picoem/target/release/m33run
export H3TB=$PWD/tools/hazard3/tb-rp2350 PICOEM_RUN=$PWD/tools/picoem/target/release/m33run

python3 bench/build.py                       # 20 benchmarks x 4 targets
bash bench/run_h3tb.sh h3tb > bench/out/h3tb_results.txt
bash bench/run_h3tb.sh h3tb_imac > bench/out/h3tb_imac_results.txt
bash bench/run_picoem.sh picoem_arm > bench/out/picoem_arm_results.txt
bash bench/run_picoem.sh picoem_rv_imac > bench/out/picoem_rv_imac_results.txt
python3 bench/analyze.py                     # -> results/embench_cycles.csv

bash tests/build_cycles.sh                   # migration cost micro-benchmarks
"$H3TB" --bin bench/out/xrt/h3tb.bin | grep XB > bench/out/xrt_h3tb.txt
"$PICOEM_RUN" arm bench/out/xrt/picoem_arm.bin > bench/out/xrt_picoem_arm.txt
python3 analysis/sched_sim.py                # -> results/scheduling_study.json
```

Expected tail of the migration demo:

```
[M33] scenario: ping-pong(k=1)
[M33]   CRC32  result=0xfb5f17bd migrations=31 steps arm/rv=16/16  OK
[M33]   FIR-f32 result=0x100743a6 migrations=31 steps arm/rv=16/16  OK
[M33]   MIX    result=0xb59e8bed migrations=31 steps arm/rv=16/16  OK
...
[M33] MIGRATION: ALL SCENARIOS MATCH single-ISA results
```

## Fidelity notes

Renode is functional, not cycle-accurate: it is used for correctness only.
Hazard3 timing comes from the cycle-exact RTL; Cortex-M33 timing from the
picoem instruction-timing model (±15–25%). Hardware validation on a Pico 2
is pending. See [results/README.md](results/README.md).

## Author

Muhammad Zalkifal Khan

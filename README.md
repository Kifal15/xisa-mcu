# XISA-MCU: Live Cross-ISA Task Migration on a Single Microcontroller

Research project exploring **concurrent mixed-ISA execution** on the Raspberry Pi
**RP2350**, which can run one Arm Cortex-M33 core and one RISC-V Hazard3 core at
the same time over shared SRAM.

**Question:** can a running task move between the two instruction sets cheaply on a
microcontroller, without a custom compiler, and when is a mixed pair of cores worth
using instead of two identical ones?

## Status

| Milestone | State |
|---|---|
| M1. Both ISAs boot side by side (simulation) | ✅ done |
| M1b. Cross-ISA shared-memory ring + zero-copy offload | ✅ done |
| M1c. Same on real Pico 2 hardware | ⏳ waiting for board |
| M2. Per-ISA profiling: Embench-IoT 1.0 + CoreMark, Hazard3 RTL (cycle-exact) + M33 model | ✅ done |
| M3. Cooperative cross-ISA scheduler (XRT) | ✅ done |
| M4. Live migration at safe points, bit-exact across ISAs | ✅ done (Renode) |
| M4b. Compiler-derived state: coroutine frame migration (`coro/`) | ✅ done (Renode and co-simulation) |
| M5a. Migration cost, configuration study, online scheduler | ✅ done (simulation) |
| M5c. Co-simulation of any two cores over one SRAM, with bank conflicts (`cosim/`) | ✅ done |
| M5b. Hardware validation, energy | ⏳ |

**Key results so far** (simulation only; details and caveats in [results/README.md](results/README.md)):
- **Suspended C++20 coroutines migrate between Arm and RISC-V** with unmodified compiler back-ends: one LLVM IR module, two images, identical frame layouts. With both cores co-simulated cycle by cycle, 50,173 migrations (ideal memory) and 50,174 (with SRAM bank conflicts) all give bit-exact results, up to 31 calls deep.
- **End-to-end migration takes about 82–84 cycles from Arm to RISC-V and 108–109 from RISC-V to Arm** (0.55–0.73 µs at 150 MHz), from the decision on one core to a repaired frame on the other. It does not depend on call depth and copies no data.
- **The number of safe points passed is a progress clock both ISAs share.** A scheduler that uses a recorded time curve against that clock finishes a median 0.1–0.4% after the theoretical optimum for workloads that contain integer tasks, with all its overheads included. It is a median 4.1% (six tasks) and 16.1% (three tasks) faster than the best static placement on the same mixed pair.
- **A mixed Arm + RISC-V pair is roughly a tie with two identical cores on these tasks.** For ten random six-task workloads the median speed-up is +1.4% over the better identical pair as measured, and +0.6% if that pair is also given ideal scheduling for free. Integer-only workloads tie or lose slightly. Floating-point-only workloads lose badly (47–88% longer), because Hazard3 has no FPU.
- **Most of the difference is software cost.** With function times and no runtime cost, the mixed pair would be a median 6.5% ahead on the same six-task workloads (`analysis/no_overhead.py`). An independent estimate from Embench, also without software cost, gives +6.4%, with the mixed pair ahead in 79% of workloads.
- **Learning each task's speed by running it on both cores does not work well on real tasks**: a median 19% from the optimum for six tasks, because safe points are unevenly spaced.
- Timing sources checked against published numbers: Hazard3 RTL 4.175 CoreMark/MHz against the 4.15 the Hazard3 project publishes for the RP2350 configuration; Cortex-M33 model 2.50 against 2.53 measured on silicon.

> **Correction (22 Dec 2026).** An earlier version of this README said migration beats the best static assignment by 9.4%. That study only compared schedules on the mixed pair. Two Arm cores would have finished the same workload sooner (2.96M vs 3.03M cycles), so the claim did not support using the mixed pair. The study has been replaced by `analysis/config_study.py`, which compares all three configurations, and by the co-simulation in `cosim/`, which runs all three.

## Layout

```
sim/        Renode model of an RP2350-like mixed-ISA chip + run script
shared/     ISA-neutral code used by both images: ring, XRT runtime, tasks
arm/        Cortex-M33 image (startup, linker script, coordinator)
riscv/      RISC-V image (startup, linker script, scheduler loop)
bench/      Embench-IoT/CoreMark harness for Hazard3 RTL and the M33 model
tests/      migration-cost micro-benchmarks, host reference
coro/       coroutine migration: runtime, IR retargeting, LAM+ scheduler, tests
cosim/      cycle-level co-simulator for any two cores, its firmware and experiments
analysis/   configuration study, scheduler study, planner check, co-simulation table
tools/      Hazard3 RTL testbench setup, picoem runner + patches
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

## Coroutine migration

LLVM fixes a coroutine's frame layout in target-independent IR. `coro/build.sh`
compiles the task module to IR once and lowers it with both back-ends, so either
ISA can resume a frame the other suspended. Only the resume/destroy pointers in
the frame header are ISA-specific; they are repaired lazily when a frame is
resumed. See the comment at the top of `coro/xcoro.hpp`.

## Co-simulation

`cosim/cosim.cpp` advances two cores in lock step, one cycle at a time, over one
shared SRAM: the Hazard3 RTL (Verilator) and the picoem Cortex-M33 timing model, in
any pairing (`am`, `aa`, `rr`). With `--banks` it also resolves SRAM bank conflicts:
each bank serves one access per cycle and the loser waits. `cosim/fw.c` is the
firmware for the mixed pair (migration tests, latency, schedulers); `cosim/pair.c`
runs the same tasks as ordinary functions on two identical cores, which is what a
developer would use instead.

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
python3 analysis/config_study.py             # Arm+Arm vs RV+RV vs Arm+RV -> results/config_study.json
python3 analysis/online_study.py             # online scheduler (about 5 min) -> results/online_study.json

# coroutine migration (needs clang 18, numpy for the studies above)
RENODE=/path/to/renode bash coro/build.sh && RENODE=/path/to/renode bash coro/run_sim.sh
bash coro/ablation_separate_ir.sh            # negative control: separate IR must break
bash coro/measure.sh                         # cycle costs on both timing models
bash coro/measure_sched.sh                   # cycles per scheduling decision
python3 analysis/check_split.py              # firmware planner vs exact solver (needs scipy)

# both cores together (needs the two tools/ setups above)
bash cosim/link.sh                           # -> cosim/xcosim
bash cosim/run_all.sh                        # every experiment, about 45 min; skips logs already present
python3 analysis/cosim_table.py              # -> the table in results/cosim_table.txt
python3 analysis/no_overhead.py              # hardware advantage without software cost -> results/no_overhead.txt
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
picoem instruction-timing model (±15–25%). The co-simulator joins the two and
adds SRAM bank conflicts, but not flash, caches or the boot sequence of the real
chip. Hardware validation on a Pico 2 is pending. See
[results/README.md](results/README.md).

## Author

Muhammad Zalkifal Khan

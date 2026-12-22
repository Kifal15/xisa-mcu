# Results (simulation study, December 2026)

All numbers here come from simulation. Nothing has been measured on a real
RP2350 yet. Each section below says which tool produced the numbers and how
much they can be trusted.

## Measurement setup

| Core | Tool | Fidelity |
|---|---|---|
| Hazard3 (RISC-V) | Official Hazard3 RTL ([Wren6991/Hazard3](https://github.com/Wren6991/Hazard3) @ `8af9929`), RP2350 configuration (`tools/hazard3/config_rp2350.vh`), Verilator 5.020 | **Cycle-exact** for the core. Zero-wait-state SRAM, the same as RP2350 SRAM execution. |
| Cortex-M33 (Arm) | picoem `rp2350-emu` 0.2.6 plus our patch (`tools/picoem/`) | **Instruction-level timing model.** The authors calibrated it on silicon. It is *not* cycle-exact (see the validation section). |
| Both, run together (functional) | Renode 1.15.3, custom RP2350-like mixed-ISA platform (`sim/`) | **Functional only.** Used to check correctness of cross-ISA execution and migration. |
| Any two, run together (timed) | `cosim/`: the RTL and the M33 model above in lock step over one SRAM | Each core as in its own row. SRAM bank conflicts are modelled with `--banks`; flash, caches, DMA and boot are not. |

Toolchain: GCC 13.2 for both ISAs (`riscv64-unknown-elf-gcc` with picolibc,
`arm-none-eabi-gcc` with newlib-nano). Flags are `-O2`, or the Hazard3 README
flags for CoreMark. The RISC-V target is `rv32imac_zba_zbb_zbs_zbkb`. Zcb and
Zcmp are left out because GCC 13 does not support them. The Arm target is
`cortex-m33`, `fpv5-sp-d16`.

## 1. Validating the simulators

**Hazard3 RTL against the Hazard3 project's own figure.** CoreMark built with the
exact flags from the Hazard3 README (GCC 15.2) scores **4.175 CoreMark/MHz**.
The project publishes **4.15 CoreMark/MHz** for the RP2350 configuration, so the
difference is +0.6% (`raw/calibration_hazard3.txt`). This shows that the RTL is
set up correctly; it is not a silicon measurement.

**picoem timing model against the Hazard3 RTL.** We ran the same RV32IMAC
binaries on picoem's Hazard3 model and on the RTL. picoem *underestimates*
cycles on every benchmark: the mean absolute error is **13.9%** and the worst
case is 39.3% (`embench_cycles.csv`, column `picoem_rv_error_pct`). The M33
model was built with the same method, so its numbers should be taken to carry
an uncertainty of roughly ±15–25%.

**Both models against silicon at plain `-O3`.** The [Stm32World measurements](https://stm32world.com/wiki/Comparing_STM32_and_RP2350_Performance)
report 2.53 CoreMark/MHz (M33) and 2.94 (Hazard3), running from cached flash with
GCC 15.2 / 16.1. Here the M33 model scores 2.50 (GCC 14.2) and 2.60 (GCC 13.2);
the RTL scores 3.26 (GCC 15.2) and 3.00 (GCC 13.2). The M33 model's
floating-point timing has not been validated separately.

**Co-simulator against the separate runs.** With ideal memory, each of the six
coroutine tasks alone on each core takes the same number of cycles in the
co-simulator as in the standalone runs to within 1.6%
(`raw/cosim/fine_short.txt` against `raw/coro_cycles.txt`; the code is placed at
different addresses).

**Bugs found along the way:**
- picoem 0.2.6 treated every cp11 encoding as UNDEFINED. FPv5-SP-D16 does
  implement the 64-bit register transfers (VLDR/VSTR.64, VLDM/VSTM .64,
  VMOV Dm<->Rt,Rt2), and GCC emits them for doubles. Fixed in
  `tools/picoem/picoem_dp_transfers.patch`.
- picoem 0.2.6 keeps the address of the last instruction fetch in one place for
  both Arm cores. With two cores running, each made the other's fetches look
  non-sequential, which slowed Arm tasks by 6 to 14% even with bank conflicts
  switched off. It would have favoured the mixed pair. The address is now kept per core
  (`tools/picoem/picoem_cosim_hooks.patch`). Single-core results are unaffected.
- Renode 1.15.3 emulates the Zbb `rol` instruction incorrectly. Results
  differed from both the Hazard3 RTL and the host reference. The Renode build
  therefore uses plain RV32IMAC.

## 2. Single-ISA performance (Embench-IoT 1.0 + CoreMark)

All 19 Embench-IoT 1.0 benchmarks and CoreMark pass their self-verification on
every target. Full data is in `embench_cycles.csv`.

- Geometric mean of cycles, Hazard3 / M33 (Embench): **1.03**. The two cores
  are roughly equal per clock overall.
- The spread between benchmarks is far larger than the model error, which
  shows that **affinity to one ISA is real and depends on the task**:
  - float-heavy code favours the M33 FPU: `minver` is **7.9x** fewer cycles on
    Arm, `cubic` is 1.8x;
  - integer and control code favours Hazard3: `statemate` is 0.53x, and
    `matmult-int`, `picojpeg` and `qrduino` are each about 0.77x.
- Zb* extensions on Hazard3: geometric-mean speedup of 1.04x. The gains are
  concentrated in crypto: `nettle-sha256` is 1.37x and `nettle-aes` is 1.22x.

## 3. Cross-ISA live migration (correctness)

`raw/renode_migration_run.txt`: three tasks (CRC32, a float FIR filter, and a
mixed float/integer task) run under five scenarios: Arm only, RISC-V only,
ping-pong every safe point (31 migrations per task), ping-pong every 3 steps,
and affinity. **Every scenario reproduces the single-ISA results bit for bit**,
and these match a host reference (`raw/host_reference.txt`). This includes
floating-point results moving between the M33 FPU and RISC-V soft-float. The
build uses `-ffp-contract=off` so that no fused multiply-add is generated.

## 4. Migration cost

Measured on a single core with the architectural cycle counter
(`tests/xrt_cycles.c`, `raw/xrt_cycles_*.txt`):

| | Hazard3 (RTL, exact) | Cortex-M33 (model) |
|---|---|---|
| release (publish context, hand over ownership) | 47 cycles | 16 cycles |
| acquire (claim ownership, read context) | 36 cycles | 19 cycles |
| policy decision | 24 cycles | 23 cycles |
| release + acquire | 84 cycles (0.56 µs at 150 MHz) | 37 cycles |

No data is copied during a migration. Task state stays in shared SRAM at the
same physical address for both ISAs. A task step costs between about 8,000
and 430,000 cycles, so one migration adds less than 1% overhead.

## 5. Coroutine migration (`coro/`, `cosim/`)

Six coroutine tasks (recursive, looping, float and integer) run on one Arm and one
RISC-V core and move between them.

**Correctness.** All results match a native host build bit for bit, up to 31 frames
deep:

| run | migrations | log |
|---|---|---|
| Renode, functional | 14,601 | `raw/coro_migration_run.txt` |
| co-simulation, ideal memory | 50,173 | `raw/cosim/fine_ideal.txt` |
| co-simulation, bank conflicts | 50,174 | `raw/cosim/fine_banks.txt` |

Negative control (`coro/ablation_separate_ir.sh`): with separate front-end runs per
ISA, 8 of 9 frame layouts differ and the run crashes when a foreign frame is resumed.

**Cost.** The code involved, measured on each core alone (`raw/coro_cycles.txt`), and
the end-to-end latency measured in the co-simulator from the decision to migrate on
one core to a repaired frame on the other, average [min, max]:

| cycles | Arm to RISC-V | RISC-V to Arm |
|---|---|---|
| release + acquire + repair innermost frame | 17 + 31 + 23 = 71 | 47 + 26 + 43 = 116 |
| end to end, ideal memory | **82** [74, 90] | **108** [100, 118] |
| end to end, bank conflicts | **84** [75, 93] | **109** [101, 120] |

The two need not add up: part of the release overlaps with the other core's acquire,
and the receiving core polls for work. The latency does not depend on call depth.

**Coroutines themselves are not free.** Slowdown of the coroutine version against
plain functions, without migration:

| task | Hazard3 | Cortex-M33 |
|---|---|---|
| queens (recursive) | 3.35x | 4.79x |
| expr (recursive descent) | 5.19x | 8.52x |
| fft (recursive, float) | 1.05x | 2.47x |
| qsort (recursive) | 1.28x | 1.32x |
| sha256 (loop) | 1.02x | 1.01x |
| pipeline (loop, mixed) | 1.01x | 1.04x |

Recursion with a few instructions per call should therefore stay as ordinary
functions. The scheduling experiments below do that: only the outer recursion levels
are coroutines (`-DXC_COARSE`).

## 6. Which core pair, in theory? (`analysis/config_study.py`)

All three RP2350 configurations get optimal preemptive schedules with migration, and
no overhead is charged. 2,000 random Embench workloads per row; the baseline is the
better uniform pair for each workload.

| tasks | mixed pair wins | median | p10 to p90 |
|---|---|---|---|
| 3 | 56% | +1.7% | -6.9% to +12.9% |
| 4 | 67% | +3.3% | -5.1% to +12.6% |
| 6 | 79% | +6.4% | -2.5% to +15.7% |
| 8 | 86% | +8.9% | -0.7% to +17.4% |

Six tasks by number of floating-point tasks (0 to 6): median -1.8, +6.4, +9.7,
+9.0, +4.9, -0.6, -5.4%. The result is sensitive to the M33 model: scaling its
cycles by 0.75 or 1.25 turns the six-task median slightly negative.

## 7. Which core pair, run for real in the co-simulator? (`cosim/`)

`cosim_table.txt`, from the logs in `raw/cosim/` with `analysis/cosim_table.py`.

- 26 random workloads built from the six tasks, fixed seed, all of them reported.
  SRAM bank conflicts are on for every pair.
- The **mixed pair** runs migratable coroutines and pays for everything: safe points,
  scheduling decisions, migrations.
- An **identical pair** runs the same tasks as ordinary functions with no runtime, on
  the best static assignment, chosen with perfect knowledge of the task times.
- "Ideal" additionally gives the identical pair free preemption and migration.
- Baseline is the better identical pair for each workload. Two Hazard3 cores were not
  simulated where even their ideal time was over 1.5 times that of two M33 cores.

Median speed-up of the mixed pair with the progress-clock scheduler [min, max]:

| workloads | over best static placement on the mixed pair | over the better identical pair | over the better identical pair, ideal | median gap to the bound |
|---|---|---|---|---|
| all six tasks (10) | +4.1% [-2.1, +11.7] | +1.4% [-3.8, +7.1] | +0.6% [-6.3, +3.4] | 0.1% |
| any three tasks (10) | +16.1% [-1.2, +34.1] | +12.2% [-19.2, +33.4] | -0.3% [-19.2, +9.7] | 0.4% |
| four integer tasks (4) | +5.9% [+5.2, +12.4] | +1.0% [-1.5, +5.5] | -2.0% [-3.3, -0.4] | 0.2% |
| two float tasks (2) | +10.1% [+5.0, +15.2] | -39.4% [-46.9, -31.8] | -39.4% [-46.9, -31.8] | 4.6% |

What this says:

- **The scheduler works.** With integer tasks in the workload it is a median 0.1 to
  0.4% from the linear-programming bound; the worst of those 24 workloads is 3.8% off.
- **Migration is worth having on a mixed pair.** It beats the best static placement in
  8 of 10 six-task and 9 of 10 three-task workloads.
- **The mixed pair is not a general win.** On these tasks it is close to a tie with two
  identical cores, and it loses clearly when everything is floating point. The large
  three-task gains over the identical pair come from balancing: three tasks often do
  not split evenly over two cores without migration, and an identical pair that could
  also migrate its tasks would close the gap.
- The theoretical study in section 6 is more favourable to the mixed pair. Embench
  programs differ more between the two cores than these tasks do, and it charges no
  overhead.

The identical pair must not be given the coroutine build. Two identical cores have no
need for ISA-neutral coroutines, and charging them for it would flatter the mixed pair.

**Hardware or software?** `analysis/no_overhead.py` recomputes every workload with the
times of ordinary functions and no runtime cost on either side (`no_overhead.txt`). The
mixed pair would then be ahead of the ideally scheduled identical pair by a median 6.5%
with six tasks (9 of 10 workloads), 6.5% with three (6 of 10) and 3.2% with integer tasks
only (4 of 4), against +0.6%, -0.3% and -2.0% measured. So most of the hardware's
advantage is consumed by the cost of coroutines and planning. These margins are smaller
than the uncertainty of the M33 model.

**Memory and quantum.** One workload (`base_*`), finish time of the mixed pair in
million cycles: 3.17 with ideal memory, 3.21 with bank conflicts and each core's code
in its own banks, 3.34 with both cores' code in the same banks. With a scheduling
quantum of 25k, 50k, 100k and 200k cycles it is 3.20, 3.21, 3.21 and 3.32.

## 8. Online scheduler (`coro/xsched.h`, `analysis/online_study.py`)

**Progress clock.** Both images come from one IR module, so the number of safe points
a task has passed means the same thing on both cores. For each task and core the
firmware records the time needed to reach 16 evenly spaced safe points and the end.
From the live counter it then knows the remaining time on either core. At each
decision it solves the two-core split of the remaining work, runs the task shared
between the cores first on Arm and last on RISC-V so the parts cannot collide, and
lets the task run until the plan calls for a change. The recording has to be made
once per task and assumes that later runs do similar work.

**Planner.** Integer only. Over 10,000 random workloads of 2 to 8 tasks its split
finishes a mean 0.041% and at most 0.398% after the exact optimum
(`analysis/check_split.py`). One decision with the progress clock costs an average of 2,700 cycles with two tasks,
3,500 with four, 4,800 with six and 6,100 with eight, about the same on both cores. The
longest of 64 random states, which needs the planner's slow path, takes 9,700
(`raw/sched_cost.txt`).

**Learning online instead.** The first version learned cycles per safe point by
running every task on both cores. In the co-simulator its median distance from the
bound is **19% for six tasks**, 12% for three and 7% for four integer tasks. Real tasks
do not space their safe points evenly: a long closing loop after the last safe point,
for example, looks like no work at all.

**Simplified simulation.** No firmware runs here, only task totals. 400 random Embench workloads per row, evenly spaced safe
points, 100k-cycle quantum, migrations and decisions charged. The baseline is the
better uniform pair with ideal scheduling at no cost (`raw/online_study.txt`):

| tasks | gap, progress clock | gap, learning online | best static placement | clock vs best uniform pair |
|---|---|---|---|---|
| 3 | 0.2% | 1.1% | 16.1% | wins 55.0%, median +1.6% |
| 4 | 0.2% | 1.2% | 6.9% | wins 66.8%, median +3.9% |
| 6 | 0.2% | 1.3% | 4.0% | wins 78.5%, median +6.2% |
| 8 | 0.2% | 1.5% | 2.7% | wins 82.2%, median +8.4% |

The "learning online" column shows how misleading the even-spacing assumption is: about 1%
here against 19% with real tasks (part of the 19% is also the trial runs on the slower core). If the remaining number of safe points is unknown as
well, the scheduler does no better than round-robin (12.5% and 10.9% for six tasks).

## Limitations

1. Nothing has run on silicon. RP2350 mixed-architecture mode (datasheet §3.9) is
   supported by the chip but not exercised here.
2. The M33 timing comes from a model. The Hazard3 timing is exact for the core.
   Bank conflicts are modelled; flash, caches, DMA and other bus masters are not.
   The alarm that ends a time slice is a device of the co-simulator; on the chip a
   timer interrupt would do this and cost some cycles.
3. Migration happens at safe points and coroutine calls/returns. Only code
   written as coroutines (or as XRT step tasks) can migrate.
4. The progress clock needs a recording per task. Tasks whose work varies strongly
   from run to run have not been studied.
5. The co-simulated workloads use six tasks of our own. Only the theoretical study
   uses Embench.
6. Energy has not been evaluated.

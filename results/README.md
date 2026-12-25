# Results (simulation study, December 2026)

All numbers here come from simulation. Nothing has been measured on a real
RP2350 yet. Each section below says which tool produced the numbers and how
much they can be trusted.

> **Correction (23 Dec 2026).** Results published here before this date used a wrong
> timing table for the Cortex-M33: it charged two cycles for every load, store and
> multiply. The RP2350 datasheet (section 3.7.4.9) gives one cycle, plus one if the next
> instruction needs the result. The model now follows the datasheet (section 1), and every
> Arm number below has been measured again. The main consequence: **the M33 is faster than
> we had reported, and a mixed pair is generally not faster than two M33 cores**, not even
> without any software cost. The earlier statements "roughly a tie" and "6.5% ahead without
> software cost" are withdrawn. The results on migration and on the scheduler hold.

## Measurement setup

| Core | Tool | Fidelity |
|---|---|---|
| Hazard3 (RISC-V) | Official Hazard3 RTL ([Wren6991/Hazard3](https://github.com/Wren6991/Hazard3) @ `8af9929`), RP2350 configuration (`tools/hazard3/config_rp2350.vh`), Verilator 5.020 | **Cycle-exact** for the core. Zero-wait-state SRAM, the same as RP2350 SRAM execution. |
| Cortex-M33 (Arm) | picoem `rp2350-emu` 0.2.6 plus our patches (`tools/picoem/`), instruction timing from the RP2350 datasheet | **Instruction-level timing model.** Matches all 11 published RP2354 cycle tests; not a cycle-exact pipeline model. |
| Both, run together (functional) | Renode 1.15.3, custom RP2350-like mixed-ISA platform (`sim/`) | **Functional only.** Used to check correctness of cross-ISA execution and migration. |
| Any two, run together (timed) | `cosim/`: the RTL and the M33 model above in lock step over one SRAM | Each core as in its own row. SRAM bank conflicts are modelled with `--banks`; flash, caches, DMA and boot are not. |

Toolchain: GCC 13.2 for both ISAs in sections 2 to 4 (`riscv64-unknown-elf-gcc` with
picolibc, `arm-none-eabi-gcc` with newlib-nano), clang 18 for all coroutine work. Flags
are `-O2`, or the Hazard3 README flags for CoreMark. The RISC-V target is
`rv32imac_zba_zbb_zbs_zbkb`. Zcb and Zcmp are left out because GCC 13 does not support
them. The Arm target is `cortex-m33`, `fpv5-sp-d16`.

## 1. Validating the simulators

**Cortex-M33 against silicon, small tests.** The authors of picoem publish 11 cycle
measurements taken on an RP2354. With the datasheet rules the model reproduces **11 of
11**; with its original table it reproduces 6. It also reproduces the 8 worked examples in
the datasheet. Both checks can be rerun: `tools/picoem/check/micro.py` and `ds_loops.py`.

**Cortex-M33 against silicon, programs.** Model cycles relative to published measurements:

| measurement | chip and memory | model, datasheet timing | model, original table |
|---|---|---|---|
| CoreMark `-O3`, GCC, 2.843/MHz | LPC55S69, SRAM on the code bus | -5% and -2% (GCC 13, 14) | +11%, +13% |
| wolfSSL 5.9.1 assembly, 9 kernels | STM32H563, flash with cache | mean -9% (-21% to -1%) | mean +26% (+14% to +50%) |
| Dhrystone, per iteration | RP2354, cached flash, both cores busy | -9%, -8% | +6%, +8% |
| CoreMark `-O3`, 2.53/MHz | RP2354, cached flash, both cores busy | -16%, -13% | -1%, +0.5% |

The model runs from memory without wait states, so it should come out a little faster than
flash-based measurements, and it does. The last row looked like a perfect match with the old
table; it was two errors that cancelled. The Hazard3 RTL, which is exact, shows the same
kind of gap against that source (-6% Dhrystone, -11% CoreMark). In the *ratio* of the two
cores on the same chip, which matters most here, these effects largely cancel: the model
is 3 to 4% (Dhrystone) and 3 to 6% (CoreMark) in favour of the M33.
Sources: [Stm32World](https://stm32world.com/wiki/Comparing_STM32_and_RP2350_Performance),
[NXP AN12284](https://www.nxp.com/docs/en/application-note/AN12284.pdf),
[wolfSSL](https://posts.wolfssl.com/2026/06/26/wolfssl-vs-mbedtls-an-apples-to-apples-benchmark-across-intel-arm-cortex-a-and-cortex-m-and-risc-v-targets/).
**Floating-point programs are not settled**: the only published figure (Whetstone) depends
too much on the compiler version.

**Hazard3 RTL against the Hazard3 project's own figure.** CoreMark built with the
exact flags from the Hazard3 README (GCC 15.2) scores **4.175 CoreMark/MHz**.
The project publishes **4.15 CoreMark/MHz** for the RP2350 configuration, so the
difference is +0.6% (`raw/calibration_hazard3.txt`). This shows that the RTL is
set up correctly; it is not a silicon measurement.

**Co-simulator against the separate runs.** With ideal memory, each of the six
coroutine tasks alone on each core takes about the same number of cycles in the
co-simulator as in the standalone runs. Moving the code to other addresses changes
Hazard3 times by up to about 4%, because of how branch targets are aligned.

**Bugs found along the way:**
- picoem 0.2.6 charges the M33 two cycles for loads, stores and multiplies (see above).
  Fixed in `tools/picoem/picoem_m33_timing.patch`; the environment variable
  `XB_M33_TIMING=crate` brings the old table back.
- picoem 0.2.6 treated every cp11 encoding as UNDEFINED. FPv5-SP-D16 does
  implement the 64-bit register transfers (VLDR/VSTR.64, VLDM/VSTM .64,
  VMOV Dm<->Rt,Rt2), and GCC emits them for doubles. Fixed in
  `tools/picoem/picoem_dp_transfers.patch`.
- picoem 0.2.6 decodes the operands of VSEL, VMAXNM and VMINNM wrongly. Clang emits
  them, and the result was a wrong answer without any error. Fixed in
  `tools/picoem/picoem_vsel.patch`.
- picoem 0.2.6 keeps the address of the last instruction fetch in one place for
  both Arm cores. With two cores running, each made the other's fetches look
  non-sequential, which slowed Arm tasks even with bank conflicts switched off. The address
  is now kept per core (`tools/picoem/picoem_cosim_hooks.patch`).
- Renode 1.15.3 emulates the Zbb `rol` instruction incorrectly. Results
  differed from both the Hazard3 RTL and the host reference. The Renode build
  therefore uses plain RV32IMAC.

## 2. Single-ISA performance (Embench-IoT 1.0 + CoreMark)

All 19 Embench-IoT 1.0 benchmarks and CoreMark pass their self-verification on
every target. Full data is in `embench_cycles.csv`.

- Geometric mean of cycles, Hazard3 / M33 (Embench): **1.23**. The M33 needs fewer cycles
  in 13 of the 19 programs.
- The preference for one ISA depends on the task: `minver` needs **8.7x** and `cubic` 2.0x
  as many cycles on Hazard3, which has no FPU; `statemate` needs 0.81x and `matmult-int`
  0.93x.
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

## 4. Migration cost of step tasks

Measured on a single core with the architectural cycle counter
(`tests/xrt_cycles.c`, `raw/xrt_cycles_*.txt`):

| | Hazard3 (RTL, exact) | Cortex-M33 (model) |
|---|---|---|
| release (publish context, hand over ownership) | 47 cycles | 14 cycles |
| acquire (claim ownership, read context) | 36 cycles | 19 cycles |
| policy decision | 24 cycles | 21 cycles |
| release + acquire | 84 cycles (0.56 µs at 150 MHz) | 34 cycles |

No data is copied during a migration. Task state stays in shared SRAM at the
same physical address for both ISAs.

## 5. Coroutine migration (`coro/`, `cosim/`)

Six coroutine tasks (recursive, looping, float and integer) run on one Arm and one
RISC-V core and move between them.

**Correctness.** All results match a native host build bit for bit, up to 31 frames
deep:

| run | migrations | log |
|---|---|---|
| Renode, functional | 14,705 | `raw/coro_migration_run.txt` |
| co-simulation, ideal memory | 50,783 | `raw/cosim/fine_ideal.txt` |
| co-simulation, bank conflicts | 50,782 | `raw/cosim/fine_banks.txt` |

Negative control (`coro/ablation_separate_ir.sh`): with separate front-end runs per
ISA, 2 of 10 frame layouts differ and the run crashes when a foreign frame is resumed.

**Cost.** The code involved, measured on each core alone (`raw/coro_cycles.txt`), and
the end-to-end latency measured in the co-simulator from the decision to migrate on
one core to a repaired frame on the other, average [min, max]:

| cycles | Arm to RISC-V | RISC-V to Arm |
|---|---|---|
| release + acquire + repair innermost frame | 18 + 31 + 18 = 67 | 48 + 17 + 32 = 97 |
| end to end, ideal memory | **73** [66, 82] | **89** [81, 98] |
| end to end, bank conflicts | **76** [67, 85] | **91** [82, 100] |

The two need not add up: part of the release overlaps with the other core's acquire,
and the receiving core polls for work. The latency does not depend on call depth. Dropping
the native stack of the suspended calls takes 35 cycles on Hazard3 and 51 on the M33, for
1, 8 or 32 nested calls alike.

**Cost of being a coroutine.** Time relative to plain functions, without migration. "Fine":
every call is a coroutine. "Coarse": only the outer recursion levels are (`-DXC_COARSE`),
which is what the scheduling experiments use. On Arm the baseline is the faster of two
builds, with and without a frame pointer (`raw/coro_cycles.txt`, `raw/coro_cycles_coarse.txt`).

| task | fine, Hazard3 | fine, M33 | coarse, Hazard3 | coarse, M33 |
|---|---|---|---|---|
| queens (recursive) | 1.84x | 2.17x | +0.9% | +1.2% |
| expr (recursive descent) | 2.63x | 3.30x | -0.2% | -1.7% |
| fft (recursive, float) | 1.01x | 1.41x | +0.5% | +0.1% |
| qsort (recursive) | 1.04x | 1.07x | +0.7% | +1.2% |
| sha256 (loop) | 1.00x | 0.99x | +0.5% | -1.4% |
| pipeline (loop, mixed) | 0.99x | 1.01x | -0.2% | +0.8% |

Until 22 Dec 2026 every coroutine call went through a trampoline, which cost 3.35x and 5.19x
for the first two tasks on Hazard3. A call now saves the caller in its frame and runs the
child as an ordinary nested call.

## 6. Which core pair, in theory? (`analysis/config_study.py`)

All three RP2350 configurations get optimal preemptive schedules with migration, and
no overhead is charged. 2,000 random Embench workloads per row; the baseline is the
better uniform pair for each workload (`raw/config_study.txt`).

| tasks | mixed pair wins | median | p10 to p90 |
|---|---|---|---|
| 3 | 43% | 0.0% | -5.4% to +3.9% |
| 4 | 49% | +0.5% | -4.6% to +5.0% |
| 6 | 60% | +1.2% | -2.7% to +5.1% |
| 8 | 65% | +1.4% | -1.8% to +4.6% |

The more floating-point tasks, the worse for the mixed pair: with 0 to 6 of them among six
tasks the median is +2.0, +1.4, +0.3, -1.3, -3.4, -6.4 and -8.7%. If the M33 needed 10% fewer
cycles than the model says, the six-task median would be -3.7%; with 10% more, +4.0%. These
times come from GCC; section 9 repeats the comparison with clang builds in the co-simulator.

## 7. Which core pair, run in the co-simulator? (`cosim/`)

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

Change in finish time of the mixed pair with the progress-clock scheduler, median [min, max].
Negative means that it finishes sooner:

| workloads | vs best static placement on the mixed pair | vs better identical pair | vs better identical pair, ideal | vs the bound (LP) |
|---|---|---|---|---|
| all six tasks (10) | -5.1% [-10.8, -1.2] | +4.0% [-0.2, +9.8] | +4.2% [+1.4, +11.2] | -0.6% [-0.9, -0.1] |
| any three tasks (10) | -9.1% [-21.4, +0.6] | -7.9% [-21.2, +26.3] | +3.6% [+1.6, +26.3] | +0.1% [-1.5, +5.9] |
| four integer tasks (4) | -4.0% [-7.3, -3.1] | -1.5% [-8.5, +1.9] | +1.5% [-0.8, +3.7] | -0.0% [-0.2, +0.0] |
| two float tasks (2) | -7.7% [-12.4, -3.0] | +53.4% [+20.1, +86.8] | +53.4% [+20.1, +86.8] | +1.3% [-2.7, +5.2] |

The bound is computed from task times measured alone in the same firmware. Tasks can run
slightly faster next to another task, so small negative values are possible.

What this says:

- **The scheduler works.** With integer tasks in the workload its median distance from the
  bound is between -0.6% and +0.1%.
- **Migration is worth having on a mixed pair.** It beats the best static placement in
  25 of 26 workloads.
- **A mixed pair is not a faster pair.** Against the better identical pair, also scheduled
  ideally it loses in 24 of 26 workloads. With three tasks it often finishes sooner than the
  identical pair as measured, but only because three tasks do not split evenly over two
  cores without migration.
- The reason is the hardware, not the software: with the times of ordinary functions and no
  runtime cost on either side (`analysis/no_overhead.py`, `no_overhead.txt`) the mixed pair
  would be a median 4.4% (six tasks), 2.8% (three) and 0.9% (integer) behind the ideally
  scheduled identical pair, and never ahead.

The identical pair must not be given the coroutine build. Two identical cores have no
need for ISA-neutral coroutines, and charging them for it would flatter the mixed pair.

The logs were made before the Embench and redundancy code was merged. The merge moved the
firmware by a few bytes; repeating `fine_banks` gives 50,781 correct migrations, average latencies of 78 and 90
cycles instead of 76 and 91, and task times that differ by up to 1.5%.

**Memory and quantum.** One workload (`base_*`), finish time of the mixed pair in
million cycles: 2.64 with ideal memory, 2.70 with bank conflicts and each core's code
in its own banks, 2.99 with both cores' code in the same banks. With a scheduling
quantum of 25k, 50k, 100k and 200k cycles it is 2.71, 2.71, 2.70 and 2.71.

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
(`analysis/check_split.py`). One decision with the progress clock costs on average 2,700
cycles with two tasks, 3,500 with four, 4,800 with six and 6,100 with eight on Hazard3, and
2,200, 2,800, 3,800 and 4,900 on the M33. The longest of 64 random states, which needs the
planner's slow path, takes 9,500 (`raw/sched_cost.txt`).

**Learning online instead.** The first version learned cycles per safe point by
running every task on both cores. In the co-simulator its median distance from the
bound is **10% for six tasks**, 7% for three and 4% for four integer tasks. Real tasks
do not space their safe points evenly: a long closing loop after the last safe point,
for example, looks like no work at all.

**Simplified simulation.** No firmware runs here, only task totals. 400 random Embench workloads per row, evenly spaced safe
points, 100k-cycle quantum, migrations and decisions charged. The baseline is the
better uniform pair with ideal scheduling at no cost (`raw/online_study.txt`):

| tasks | gap, progress clock | gap, learning online | best static placement | clock vs best uniform pair |
|---|---|---|---|---|
| 3 | 0.2% | 1.0% | 14.5% | wins 44.0%, median 0.0% |
| 4 | 0.2% | 1.0% | 6.4% | wins 46.2%, median +0.1% |
| 6 | 0.2% | 1.1% | 3.7% | wins 61.0%, median +1.2% |
| 8 | 0.2% | 1.3% | 2.4% | wins 61.3%, median +1.2% |

The "learning online" column shows how misleading the even-spacing assumption is: about 1%
here against 10% with real tasks. If the remaining number of safe points is unknown as
well, the scheduler does no better than round-robin (12.9% and 8.0% for six tasks).

## 9. Embench programs as migratable tasks (`cosim/embench/`)

Sections 7 and 8 use six tasks of our own. Here all 19 Embench-IoT 1.0 programs run as
migratable tasks in the co-simulator, with the corrected M33 timing (RP2350 datasheet,
section 3.7.4.9) and separate fetch and data ports. Tables: `embench_cosim_table.txt`
(`analysis/embench_table.py`), logs: `raw/embench_cosim/`.

**How a program becomes a task.** The Embench sources are not modified. One coroutine per
program runs the program's own `benchmark_body` once per loop turn, with a safe point
between turns; everything inside a turn is ordinary C. Six programs with long turns have
further safe points where their source has a call or an outer loop: `cubic` (each equation),
`nbody` (each energy sum), `st` (each statistic), `picojpeg` (each image block), `qrduino`
(each mask) and `wikisort` (each test array, before filling and before sorting). `huffbench`
is one long function and keeps one safe point per 209,000 M33 cycles; one sort of `wikisort`
takes up to about 390,000.

**Shared data.** Each source file is compiled to IR once. `share.py` then makes all its
variables and constants external and puts them in sections that the linker places at the
same address in both images; `xcheck_data.py` compares addresses and contents after
linking. Tables of function addresses stay private to each image (`sha256`, `wikisort`).
`picojpeg` keeps a callback address in a variable, which is stored again before every block.

**Inclusion.** The criteria were technical: enough SRAM, no function addresses that must
survive a safe point, and the program's own check passes. No program had to be excluded.

**Correctness.** In the test runs all 19 programs migrate at every safe point, then at random, then under
the scheduler, with ideal memory and with bank conflicts (1,415 migrations). Every run
passes the program's own check, returns the same value as a native x86-64 build, and leaves
all variables with the same values as the run on Arm alone. At every safe point the
firmware searches the state that moves for code addresses. It finds the resume address in the frame
header and the `picojpeg` callback; one further match in `picojpeg` is a word of small
counters.

**Fair baseline.** The identical pairs run the original benchmark loop as ordinary
functions, compiled by the same clang 18 with the same flags for each ISA, without safe
points or runtime. As in the migratable build, Arm code has no frame pointer. Reset and result check are outside the timed part on every pair. Task data
is in the same place as for the mixed pair; a second run gives each core its data in its own banks.
`long double` is 64 bits everywhere. The RISC-V ABI would use 128 bits, which slowed
`cubic` on Hazard3 in section 2. `cubic`, `nbody` and `st` use double precision, which is
software on both cores here; the double-precision coprocessor of the RP2350 is not used.

**Cost of being a task.** Without migration, tasks take between 1.6% less and 4.6% more time than the ordinary
functions on the M33 (median +0.2%) and between 1.1% less and 5.7% more on Hazard3 (median +0.6%). The largest
costs belong to programs with turns of 1,000 to 3,000 cycles. Negative values come from
different optimisation: the shared IR passes through the optimiser twice.

**Workloads.** Fixed seed, all reported: 20 of six different programs and 10 of three, each
program for 0.3 to 2 M cycles on its faster core (`nbody` 3.0 M, because one turn is not
shortened). Speed-up of the scheduled mixed pair, median [min, max] and workloads ahead:

| baseline | six programs (20) | three programs (10) |
|---|---|---|
| best static placement on the mixed pair | +2.5% [-0.1, +8.0], 19 | +11.6% [-0.6, +15.6], 8 |
| better identical pair, measured | -3.6% [-6.7, -0.1], 0 | +2.1% [-12.8, +20.0], 7 |
| better identical pair, ideally scheduled | -5.2% [-9.6, -2.1], 0 | -4.7% [-12.8, +1.3], 1 |
| the same without software cost on either side | -3.9% [-7.4, -0.7], 0 | -2.6% [-8.0, +0.1], 1 |
| finish time after the linear-programming bound | +0.4% [-0.5, +1.4] | +1.3% [+0.0, +4.2] |

- Migration and the scheduler carry over to programs that we did not write: the scheduler
  stays close to the bound and beats the best static placement in 27 of 30 workloads.
- **Two M33 cores are the better choice for these programs.** They need fewer cycles than Hazard3
  in 17 of 19 programs, so even without software cost the mixed pair is ahead in only 1 of
  30 workloads, by 0.1%. The gains with three programs come from balancing: they vanish against an
  identical pair that is ideally scheduled.
- Two Hazard3 cores were never the better identical pair.
- With each core's data in its own banks the medians against the measured pair are -3.6% and +1.9%.
- The comparison of core pairs depends on the M33 model. If all M33 times were 10% longer, the
  mixed pair would be ahead without software cost in 15 of 20 six-program workloads (median
  +0.4%); if they were 10% shorter, in none (-8.3%).

## 10. Redundant execution across the two ISAs (`coro/xdmr.h`, `cosim/dmr.c`)

The same task runs on both cores, each on its own copy (replica) of all its data. At safe points
with the same number the cores stop, compare their complete state word by word, and write one
checkpoint that depends neither on the address nor on the ISA. On a mismatch both go back to the
last checkpoint. If one core crashes or falls silent, the other one finishes alone from there,
also if the lost core had the other ISA. Two replicas cannot tell who is right, so if they disagree
four times in a row the pair stops without a result.

Tables: `dmr_tables.txt` (`analysis/dmr_table.py`, which refuses to print if a run is missing,
doubled or unexpected). Logs: `raw/dmr/`. Everything can be repeated with `cosim/dmr_run.py`.

**Do two compiler back-ends leave the same state?** Yes. With every call a coroutine and a check at
every safe point, the Arm and RISC-V replicas compared 1,146,438 words. The unequal ones were 89,949
pointers into the replicas and 19,446 resume addresses in frame headers, nothing else. The 216
fault-free runs with 3,165 checks gave no false alarm.

**Cost without faults.** Run time relative to the unprotected task on one Arm core, with a check at
every 4th safe point:

| | one RISC-V core, unprotected | Arm + RISC-V | Arm + Arm | Arm + Arm, compiled with -O2 / -O1 |
|---|---|---|---|---|
| queens | 1.2 | 1.4 | 1.3 | 1.3 |
| expr | 1.4 | 1.6 | 1.2 | 1.3 |
| qsort | 1.0 | 2.2 | 2.1 | 2.3 |
| sha256 | 1.0 | 1.9 | 1.8 | 1.9 |
| fft | 26 | 28 | 2.1 | 2.3 |
| pipeline | 6.7 | 6.9 | 1.1 | 1.9 |

Hazard3 has no FPU, which makes the mixed pair very slow for floating-point tasks. Redundancy itself,
measured against the slower core of the pair, adds a median 21% to the mixed pair (57% to two Arm cores).

**Random faults in one core.** One flipped bit per run, in a live word of a replica, in a loaded
value, or in an Arm register (the Hazard3 RTL gives no simple access to registers). Shorter inputs, a
check at every second safe point.

| | runs | no effect | repaired by rollback | finished by the other core | no result | **wrong, unnoticed** |
|---|---|---|---|---|---|---|
| one Arm core, unprotected | 5,400 | 49% | - | - | 9% | **42%** |
| one RISC-V core, unprotected | 3,600 | 35% | - | - | 20% | **45%** |
| Arm + Arm | 5,400 | 36% | 55% | 9% | 0.7% | **0** |
| RISC-V + RISC-V | 3,600 | 20% | 65% | 15% | 0.7% | **0** |
| Arm + RISC-V | 5,400 | 37% | 48% | 13% | 1.8% | **0** |

A further 18,000 faults on two Arm cores gave no wrong result either. Two identical cores are as good
as two different ones here: a random fault hits only one of them.

**The same decoder error in every Arm core.** Shipped cores have had errors that give wrong results: a
division that can write to the wrong register (Cortex-M23 erratum 856621), one that may not write its
result at all (Cortex-M4 erratum 776924), a vector move that takes the wrong operand (Cortex-M55 erratum 1735179).
Here the decoder of every Arm core (a) misreads one bit in all instructions of one kind, (b) misreads
one bit in all instructions with one encoding, or (c) turns all instructions of one kind into no-ops.
Startup code and the checker itself are hit as well. Unlike the real ones, these errors are always active.

Share of runs that released a wrong result without notice:

| | (a) 3,500 runs | (b) 3,500 runs | (c) all 442 cases | of the 1,761 errors that make one Arm core silently wrong |
|---|---|---|---|---|
| one Arm core, unprotected | 19.6% | 26.7% | 31.4% | |
| Arm + Arm, same code | 12.6% | 27.5% | 21.0% | 72% |
| Arm + Arm, -O2 / -O1 | 8.4% | 6.9% | 12.4% | 26% |
| Arm + Arm, -O2 / -O0 | 5.7% | 1.6% | 6.6% | 12% |
| **Arm + RISC-V** | **0** | **0** | **0** | **0** |

For the mixed pair that is 0 of 7,442 runs (95% confidence: below 0.05%). It gave the right result in 60% of them, mostly
because the Arm core failed and RISC-V finished alone, stopped in 40%, and neither finished nor stopped in 0.5%.
Compiling the two copies differently, the usual remedy, helps but does not close the gap: a broken
division gives the same wrong quotient whatever surrounds it. Its advantage is that both cores keep their FPU.

**The same change of the task's code in every Arm image**, one bit of one executed instruction, 100 for
each of seven tasks: two Arm cores release 206 wrong results in 700 (one unprotected core: 163), the mixed
pair none. 59 of the 206 changes affect only code that suspends or resumes a task, which an
unprotected task never runs. A second set of 700, drawn after the last change to the runtime: 210 and none.
With 350 such changes in the checker instead of the task: 2 and none.

A real example: picoem 0.2.6 decodes VSEL wrongly (section 1). With that error switched on, a
task that uses it is silently wrong on one Arm core and on two. The mixed pair stops.

**What these experiments changed.** The version before them had passed all other tests, but released 2 wrong
results in 1,634 runs with decoder errors on the mixed pair (`raw/dmr_early/`). A faulty core can take part in
the protocol and get it wrong. The rules that follow from this:

1. Nothing is used that only one core has checked. Both compare everything and sign both checksums.
2. A core copies what it needs from memory that the other one can write, checks it, and never reads it again.
3. A core that is given up although it kept its deadlines objects.
4. The result of one core alone counts only if the other one crashed or fell silent, and neither objected nor stopped
   because of a disagreement. Whoever uses the result applies this rule.
5. Write protection is switched on by the first instructions after reset, without a branch.

A search with 7,800 further random errors then found no wrong result. All numbers above come from later runs of the unchanged
final version.

**Loss of a core.** In 720 runs one core stopped or took a trap at a random time. The other finished
with the right result every time, in 132 of them RISC-V after Arm, in 108 Arm after RISC-V. Median time from
the failure to the resumed task: 6,100 cycles after a trap, 21,100 after a silent stop.

**Ablations.** Without the write protection between the cores (MPU, PMP), 3 of 10,800 random faults
ended silently wrong. Not clearing frames at allocation led to no wrong result either (5,400 faults). With
each core checking only one half of the state in normal rounds (`XD_F_HALF`), 3,942 runs with decoder errors gave no wrong result, and the cost
falls from 21% to 18%; an earlier version did let one through for this reason, so checking everything is the default.

**Not covered:** errors in the task's source or in the shared compiler stages up to CoroSplit; faults
in power, clock, SRAM control or bus; faults after a core has been lost, when the survivor runs without
protection. Task and runtime run at the same privilege level, so a core could in principle switch off its own write
protection by accident.

## Limitations

1. Nothing has run on silicon. RP2350 mixed-architecture mode (datasheet §3.9) is
   supported by the chip but not exercised here.
2. The faults are simulated: single bit flips and changed instructions, not radiation or real
   design errors.
3. The M33 timing comes from a model. The Hazard3 timing is exact for the core.
   Bank conflicts are modelled; flash, caches, DMA and other bus masters are not.
   The alarm that ends a time slice is a device of the co-simulator; on the chip a
   timer interrupt would do this and cost some cycles.
4. Migration happens at safe points and coroutine calls/returns. Only code
   written as coroutines (or as XRT step tasks) can migrate.
5. The progress clock needs a recording per task. Tasks whose work varies strongly
   from run to run have not been studied.
6. The workloads of section 7 use six tasks of our own; section 9 repeats the comparison with
   19 Embench programs. In both, the recorded run and the scheduled run do the same work.
7. Energy has not been evaluated.

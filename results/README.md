# Results (simulation study, December 2026)

All numbers here come from simulation. Nothing has been measured on a real
RP2350 yet. Each section below says which tool produced the numbers and how
much they can be trusted.

## Measurement setup

| Core | Tool | Fidelity |
|---|---|---|
| Hazard3 (RISC-V) | Official Hazard3 RTL ([Wren6991/Hazard3](https://github.com/Wren6991/Hazard3) @ `8af9929`), RP2350 configuration (`tools/hazard3/config_rp2350.vh`), Verilator 5.020 | **Cycle-exact** for the core. Zero-wait-state SRAM, the same as RP2350 SRAM execution. |
| Cortex-M33 (Arm) | picoem `rp2350-emu` 0.2.6 plus our patch (`tools/picoem/`) | **Instruction-level timing model.** The authors calibrated it on silicon. It is *not* cycle-exact (see the validation section). |
| Both, run together | Renode 1.15.3, custom RP2350-like mixed-ISA platform (`sim/`) | **Functional only.** Used to check correctness of cross-ISA execution and migration. |

Toolchain: GCC 13.2 for both ISAs (`riscv64-unknown-elf-gcc` with picolibc,
`arm-none-eabi-gcc` with newlib-nano). Flags are `-O2`, or the Hazard3 README
flags for CoreMark. The RISC-V target is `rv32imac_zba_zbb_zbs_zbkb`. Zcb and
Zcmp are left out because GCC 13 does not support them. The Arm target is
`cortex-m33`, `fpv5-sp-d16`.

## 1. Validating the simulators

**Hazard3 RTL against the published silicon figure.** CoreMark built with the
exact flags from the Hazard3 README (GCC 15.2) scores **4.175 CoreMark/MHz**.
The published RP2350 figure is **4.15 CoreMark/MHz**, so the difference is
+0.6% (`raw/calibration_hazard3.txt`).

**picoem timing model against the Hazard3 RTL.** We ran the same RV32IMAC
binaries on picoem's Hazard3 model and on the RTL. picoem *underestimates*
cycles on every benchmark: the mean absolute error is **13.9%** and the worst
case is 39.3% (`embench_cycles.csv`, column `picoem_rv_error_pct`). The M33
model was built with the same method, so its numbers should be taken to carry
an uncertainty of roughly ±15–25%.

**M33 model against independent silicon reports.** The model gives 2.5–2.95
CoreMark/MHz depending on GCC flags. Published silicon measurements of the
RP2350 Arm cores with GCC fall between 2.5 and 2.9. Arm's own 4.02 figure uses
armclang and is not directly comparable.

**Bugs found along the way:**
- picoem 0.2.6 treated every cp11 encoding as UNDEFINED. FPv5-SP-D16 does
  implement the 64-bit register transfers (VLDR/VSTR.64, VLDM/VSTM .64,
  VMOV Dm<->Rt,Rt2), and GCC emits them for doubles. Fixed in
  `tools/picoem/picoem_dp_transfers.patch`.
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

## 5. Scheduling study (trace-driven, measured costs)

`analysis/sched_sim.py` runs two cores concurrently with step-granular
migration, using the measured per-step costs (Hazard3 from RTL, M33 from the
model) plus the measured migration cost.

| Policy | Makespan (Mcycles) | Compared with best static assignment |
|---|---|---|
| Arm only | 5.38 | -60.8% |
| best static assignment (no migration) | 3.35 | 0 |
| naive phase affinity | 5.38 | -60.8% |
| online earliest-finish-time with migration | 3.03 | **+9.4%** |
| offline optimised migration plan | 3.03 | **+9.4%** |
| lower bound (divisible load) | 2.76 | +17.4% |

**Sensitivity analysis:** the M33 costs were scaled by ±25% to cover the timing
model's error band. The offline plan still beats the best static assignment at
every scale, by **4.3% to 15.3%**. The online heuristic is *not* robust: it
ranges from -15% to +17%. An online policy that holds up under that error is
left for future work.

## Limitations (to state in the paper)

1. The M33 timing comes from a model. The Hazard3 timing is exact for the core,
   but the bus model is idealised: no contention between the two cores and no
   flash/XIP effects.
2. The two cores have never run together on silicon. RP2350 mixed-architecture
   mode (datasheet §3.9) is supported but unvalidated here.
3. Migration happens only at programmer-defined safe points, and tasks keep
   ISA-neutral state in shared memory. Automatic stack transformation is
   future work.
4. Energy has not been evaluated.

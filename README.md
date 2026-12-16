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
| M2. Per-task ISA affinity profiling | ⏳ |
| M3. Cooperative cross-ISA scheduler | ⏳ |
| M4. Live migration at safe points (register + stack translation) | ⏳ |
| M5. Evaluation: latency, overhead, deadlines, energy | ⏳ |

## Layout

```
sim/       Renode model of an RP2350-like mixed-ISA chip + run script
shared/    ISA-neutral definitions used by both images (ring, layout)
arm/       Cortex-M33 image (startup, linker script, main)
riscv/     RV32IMAC+Zba/Zbb/Zbs image (startup, linker script, main)
scripts/   build + run helpers
docs/      research notes and roadmap
```

## Memory map (current)

| Region | Address | Owner |
|---|---|---|
| Arm image (flash/XIP) | `0x10000000` | Cortex-M33 |
| RISC-V image (flash/XIP) | `0x10040000` | Hazard3 |
| Arm RAM + stack | `0x20000000`–`0x2003FFFF` | Cortex-M33 |
| RISC-V RAM + stack | `0x20040000`–`0x2007FFFF` | Hazard3 |
| Shared region (SRAM8) | `0x20080000` | both |

## Build and run (simulation)

Requirements: `clang` + `lld` (LLVM 16+, targets both ISAs), `make`,
[Renode](https://renode.io) 1.15+.

```bash
make
RENODE=/path/to/renode ./scripts/run_sim.sh
```

Expected output:

```
=== Arm Cortex-M33 (uart0) ===
[M33] boot: Arm Cortex-M33 core up
[M33] RISC-V core reported ready
[M33] PING reply arg0=0xffffedcb
[M33] CRC32 on Arm   = 0x5d3de8ed
[M33] CRC32 on RISC-V= 0x5d3de8ed
[M33] RESULT: MATCH - cross-ISA offload OK
[M33] done
=== RISC-V Hazard3-class (uart1) ===
[RV32] boot: RISC-V core up
[RV32] shared region found, serving requests
[RV32] computed CRC32 over shared buffer
[RV32] stop
```

## Notes on the simulator

The Renode model is **functional, not cycle-accurate**. It is used for
development and correctness. Timing and energy results for the paper come from
real RP2350 hardware.

## Author

Muhammad Zalkifal Khan

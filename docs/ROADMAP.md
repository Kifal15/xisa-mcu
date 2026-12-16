# Research roadmap

## Research question
Can a running task be migrated live between two different ISAs (Arm v8-M and
RV32) on a single commodity microcontroller with shared memory, fast enough to
be useful for real-time and energy-aware scheduling?

## Prior work (checked Dec 2026)
- Arm vs RISC-V benchmarking on RP2350 (Lafayette thesis): single-ISA
  comparison only, no concurrent use.
- RIOT OS port to RP2350 (HAW Hamburg BSc thesis): multicore tests on Arm only;
  heterogeneous core use left as future work.
- Heterogeneous-ISA migration on servers (Popcorn Linux x86<->RISC-V, Unifico
  2026): needs separate memories or heavy state transformation.
- Gap: no live cross-ISA migration on a single MCU die with shared SRAM.

## Status (Dec 2026)
M1, M2, M3, M4 and the simulation part of M5 are done; see results/README.md.
Remaining: hardware validation (M1c/M5b), energy, a robust online policy,
automatic stack transformation for arbitrary C (beyond safe-point tasks).

## Plan
1. **M1 (done, sim):** boot both ISAs, SPSC ring over shared SRAM, zero-copy offload.
2. **M1c (hardware):** reproduce M1 on a Pico 2 in mixed mode (ARCHSEL per core).
3. **M2:** benchmark suite (CRC, AES, FIR, matrix, sort, bit-manipulation);
   per-task cycle and energy profile on each ISA.
4. **M3:** cooperative scheduler; static ISA placement from M2 profiles.
5. **M4:** live migration
   - Compile each task for both ISAs with a common frame layout.
   - Migration only at compiler-inserted safe points (equivalence points).
   - Translate live variables, not raw registers; heap and globals stay put in
     shared SRAM (no copy).
6. **M5:** evaluation: migration latency, code-size overhead, deadline-miss
   rate under load, energy versus Arm-only / RISC-V-only / static placement.

## Target venues
- Letters/journals: IEEE Embedded Systems Letters, MDPI Electronics/Sensors
- Conferences: LCTES, EMSOFT, RTAS (workshops first if needed)

## Hardware needed
- Raspberry Pi Pico 2 (RP2350)
- Debug probe (Raspberry Pi Debug Probe or a second Pico as picoprobe)
- USB power meter or INA219 for energy measurements

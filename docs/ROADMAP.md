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
- Unifico (CC 2024, extended in arXiv:2512.24530) gives x86-64 and ARMv8 one stack
  layout by modifying LLVM back-ends. We get a common layout from coroutine
  lowering with unmodified back-ends.
- Comparing progress across ISAs is not new: Perelman et al. (Cross Binary Simulation
  Points, ISPASS 2007) match program points between binaries, and Prodromou, Venkat and
  Tullsen (PMAM 2019) define a cross-ISA progress metric. Here the common clock comes
  for free from the migration mechanism and drives an on-chip scheduler.
- Gap: no live cross-ISA migration on a single MCU die with shared SRAM found.

## Status (Dec 2026)
M1, M2, M3, M4 and the simulation part of M5 are done; see results/README.md.
Also done: compiler-derived migration state (coroutines), a co-simulator for any two
cores with SRAM bank conflicts (`cosim/`), and a scheduler driven by a progress clock
that both ISAs share, a median 0.1-0.4% from the optimum when integer tasks are present.

What we learned: migration itself is nearly free (about 80 to 110 cycles), and it
clearly helps a mixed pair. A mixed pair is not a throughput win over two identical
cores in general; on our tasks it is about a tie.

Remaining:
- hardware validation (M1c/M5b): boot in mixed mode, latency, the same workloads;
- energy, which may separate the configurations more than time does;
- Embench programs, not only our six tasks, in the co-simulator;
- tasks whose work varies between runs, for which a recorded progress clock is only
  an estimate;
- deadline-driven rather than makespan-driven scheduling.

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

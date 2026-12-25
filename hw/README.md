# Hardware kit: run the experiments on a Raspberry Pi Pico 2

> **UNTESTED ON HARDWARE.** No part of this kit has run on a real RP2350 yet. It was
> tested only in an emulator (see [What was tested](#what-was-tested)). Expect the first
> run on a board to need fixes; the likely places are [listed below](#where-it-will-probably-fail-first).

Four firmware files repeat the paper's experiments on the chip: migration latency, task
times on each instruction set, and the mixed pair against two Arm and two RISC-V cores.
A script runs them all and compares the result with the co-simulation.

## You need

- a Raspberry Pi Pico 2 (a Pico 2 W should also work, but its LED stays dark)
- a USB cable that carries data, not only power
- a computer with Python 3.8 or newer

Nothing has to be wired. A 3.3 V USB-UART adapter (GP0 = board TX, pin 1; GND, pin 3; 115200 8N1)
is only needed if USB shows nothing.

## Run it (Windows)

1. Download this repository (Code > Download ZIP) and unpack it.
2. Install Python from python.org and tick "Add python.exe to PATH".
3. Open a terminal in the unpacked folder and type:
   ```
   python -m pip install pyserial
   python hw\capture.py
   ```
4. Hold the **BOOTSEL** button on the board, plug in the USB cable, let go. A drive called
   **RP2350** appears. Do nothing with it; the script copies the first file itself.
5. Wait a minute or two. The drive and the serial port appear and disappear a few times.

On Linux and macOS use `python3` and `hw/capture.py`; the RP2350 drive must be mounted.

The script loads the four kits one after the other and prints the comparison. The logs are
in `results/raw/hw/`. If it stops halfway, `python hw\capture.py 3 4` continues with kits 3 and 4.

### By hand, without Python

1. Hold BOOTSEL, plug in the cable, and drag `hw/prebuilt/1_smoke.uf2` onto the drive RP2350.
2. The board restarts and works. **The serial port appears only when all runs are finished**
   (1 to 15 s), so that USB cannot disturb a measurement.
   LED blinking slowly: all passed. Fast: something failed.
3. Find the port in Device Manager (Ports, "USB Serial Device"), open it in PuTTY (Serial, 115200).
   The log is printed when the terminal connects.
4. Keys: `p` print again, `r` run again, `b` back to the USB drive for the next file.
5. Save the terminal output to a file and import it on any computer: `python hw/capture.py --log FILE`.

| File | What it does |
|---|---|
| `1_smoke.uf2` | Only proves mixed mode: both cores report who they are, exchange messages, share the clock, a lock and an atomic counter |
| `2_mixed.uf2` | Arm + RISC-V: about 50,000 migrations with their latency, task times, schedulers, 26 random workloads |
| `3_arm_arm.uf2` | Cortex-M33 timing micro-tests, then the same workloads as ordinary functions on two Arm cores |
| `4_riscv_riscv.uf2` | The same on two RISC-V cores (only the workloads the simulation also ran) |

Start with `1_smoke`. If it does not end in `SMOKE OK`, the others will not work either.

## What to expect

`1_smoke` should print lines like these (numbers from the emulator):

```
smoke core0 arm cpuid 0x410fd213 sio 0 ok
smoke core1 riscv misa 0x40901105 marchid 0x0000001b mimpid 0x86fc4e3f sio 1 ok
smoke message arm->rv avg 11 min 10 max 12 clock-went-back 0 ok
smoke alarm arm late min 43 max 46 past 1 cancel 1 ok
smoke lock count 200000 of 200000 cycles-each 15 ok
SMOKE OK
```

[`test/emulator_output.txt`](test/emulator_output.txt) shows the whole comparison, made from
emulator logs. What the co-simulator predicts for the board (`results/raw/cosim/`):

| | Predicted |
|---|---|
| Migration Arm to RISC-V / RISC-V to Arm (`fine_banks`) | 76 / 91 cycles |
| Results of all tasks after about 50,000 migrations | identical to the reference |
| Six tasks: mixed pair with scheduler against the better identical pair, median finish time | 4.0% later |
| Same against the best static placement on the mixed pair | 5.1% sooner |

How to read the comparison:
- `RESULT MISMATCH` or `FAILED` anywhere is a bug, never a measurement effect.
- A timing difference of a few percent is normal. The workloads share one pair of images whose
  repetition table is changed after loading, so code sits at slightly different addresses than in the
  published simulations. In the co-simulator this changed finish times by up to 0.75% for two mixed
  workloads and up to 3.1% for three identical-pair workloads.
- Larger differences in Arm times point to the Cortex-M33 timing model. Look at the micro-tests
  at the end: they show which instruction pattern is off.

## If something goes wrong

| You see | Do this |
|---|---|
| No drive RP2350 | Hold BOOTSEL *before* plugging in; try another cable, a power-only cable does this |
| Drive appears again at once after copying | The boot ROM rejected the image. Check with `picotool info -a FILE`; copy the file again |
| No serial port after 60 s | LED dark or steady: the host program hangs. Connect a UART adapter, which prints each run as it ends. LED blinking: USB problem, try another port |
| `#HW error ARCHSEL write ignored` | The chip's OTP forbids RISC-V. Read `CRIT0` and `CRIT1` with `picotool otp get` |
| `#HW error core 1 ...` | See points 1 to 3 below |
| `#HW error no end within the time limit` | A run hung and the watchdog ended it after 10 s; the next runs still count. A `#HW fault` line gives cause (Arm: exception number + CFSR << 8; RISC-V: mcause) and pc. Look the pc up in `build/hw/*/*.elf` |

## Where it will probably fail first

1. **Waking core 1 (most uncertain).** The RISC-V boot ROM waits for its start command asleep in
   `h3.block`. The datasheet says `h3.unblock` wakes it from another RISC-V core, and `SEV` wakes an
   Arm core from an Arm core. It does not say that `SEV` from Arm wakes RISC-V. If not, the
   kit falls back to a second method that needs no event (`blind()` in `host/core1.c`) and
   the log says `timed-start-tries N`. *Hint:* if both fail, stop core 1 with a debugger: a pc
   near `0x76f4` (ROM version 4; the log's second line shows the version) means it is still asleep in the ROM.
2. **ARCHSEL taking effect.** It is sampled when core 1 leaves reset; the kit resets only core 1
   through the PSM. *Hint:* `ARCHSEL_STATUS did not change` means that reset is not enough. Then set
   ARCHSEL to 2 and restart the whole chip through the watchdog, as the boot ROM does.
3. **Arm core 1 after a reset** (`3_arm_arm`). It waits for a salt value for its redundancy
   coprocessor. The SDK relies on it surviving a PSM reset; if core 1 stays silent the kit writes
   a new one. *Hint:* a hang in the first `_aa` run, with an NMI, points here.
4. **The clock.** Everything is timed with the SIO timer MTIME in full-speed mode, one count per
   clk_sys cycle. *Hint:* times about 150 times too small mean it still counts microseconds.
5. **The alarm.** MTIMECMP interrupt, IRQ 29 on Arm, machine timer interrupt on RISC-V.
   *Hint:* the `smoke alarm` lines test it on each core; `late` should be tens of cycles.
6. **The log after a watchdog reset** is kept in SRAM. *Hint:* `the log before this point was lost`
   means SRAM did not survive; the remaining runs are still valid.

## How it works

`host/` is a pico-sdk program in flash on core 0; its RAM is 0x20020000-0x2003FFFF. For each run it
copies two payload images to SRAM, starts core 1 and calls the core 0 image. The payloads are the
co-simulator's own programs (`cosim/fw.c`, `cosim/pair.c`, `coro/`), built by `cosim/build.sh` with
the same flags and addresses. Only `payload/plat_rp2350.h` and the start-up files differ.

| Address | Bank | Use while a run is active |
|---|---|---|
| 0x20000000 | SRAM0-3 | core 0 code and stack, module constants |
| 0x20020000 | SRAM0-3 | host program (idle) |
| 0x20040000 | SRAM4-7 | shared task data |
| 0x20060000 | SRAM4-7 | core 1 code and stack |
| 0x20080000 | SRAM8-9 | log buffer, alarm and fault records |

Hardware facts used, with their source (datasheet = RP-008373-DS-4; headers are in pico-sdk 2.3.1,
`src/rp2350/hardware_regs`):

| Fact | Source |
|---|---|
| `OTP.ARCHSEL` (0x40120158, bit 1 = core 1), sampled when a core's reset is released; `ARCHSEL_STATUS` at +0x15c | datasheet 3.9, `regs/otp.h` |
| Reset of core 1: `PSM.FRCE_OFF` bit 24 | `regs/psm.h`, SDK `multicore_reset_core1()` |
| Start sequence 0, 0, 1, vector table, stack pointer, entry, each word echoed; vector table goes to `mtvec` on RISC-V | datasheet 5.3; `riscv_bootrom_rt0.S` in pico-bootrom-rp2350 |
| `h3.unblock` also reaches the core that executes it | datasheet 3.4 |
| Salt: writing it twice is a fault | datasheet 3.6.3 |
| `MTIME_CTRL.FULLSPEED`; MTIME shared, MTIMECMP one per core; usable from Arm; IRQ 29 | `regs/sio.h`, datasheet 3.2 |
| Arm `ldrex`/`strex` and RISC-V `amoadd.w` work on the same word through the global monitor | datasheet 3.9.2 |

Errata checked (steppings A2 to A4): **E2** (writes to some SIO registers release a hardware
spinlock): not affected, the runtime uses Peterson's lock and the SDK software locks. **E10** (UF2
download with a partition table, A2): the files start with the extra block picotool adds. **E12** (USB
needs clk_sys above clk_usb): 150 against 48 MHz. **E19** (reboot hang, A2): only bit PROC1 of FRCE_OFF is
used, which is exempt. **E30** (reboot with zero delay): not used.

Memory ordering: SRAM is not cached, and the runtime orders its accesses with `dmb` and
`fence rw,rw`, which both architectures define strongly enough for Peterson's lock. We found no
statement on ordering between the cores in the datasheet sections we read, so the smoke test checks it
with 200,000 contended lock operations.

## What was tested

All in simulation:
- **Whole kits, in an emulator that runs a copy of the RP2350 boot ROM** (it reports version 4; [rp2350js](https://github.com/c1570/rp2350js),
  extended to one Arm and one RISC-V core by `test/emu.js`): UF2 loading, boot, architecture
  switch, launch of core 1, all 63 runs of the four files with correct results, USB serial output.
- **Failures provoked there:** SEV not waking core 1, ARCHSEL refused, salt lost, core 1
  hanging, SRAM lost in the reset, run again by key.
- **Images:** `picotool info` accepts the image definitions; family IDs `rp2350-arm-s` and
  `rp2350-riscv`; the co-simulator's own images are unchanged byte for byte by the platform header.
- **Shared images for all workloads:** five workloads repeated in the co-simulator with
  `test/cosim_check.sh`.
- `capture.py`: importing and comparing logs; copying, reading and restarting against a simulated drive and serial port on Linux.

Not tested: anything on a chip; `capture.py` with a real board or on Windows; the restart into BOOTSEL
(key `b`). In the emulator the event wiring between the two kinds of core, the
exclusive monitor and what a reset keeps are assumptions written into `test/emu.js`, so it cannot settle
points 1, 3 and 6 above.

## Build

```
RISCV_GCC_DIR=/path/to/riscv-gcc-with-newlib/bin bash hw/build.sh       # -> hw/prebuilt/*.uf2
```
Needs the tools of `cosim/build.sh`, CMake, Ninja, and for the RISC-V host program a GCC with newlib
(for example xPack `riscv-none-elf-gcc`). pico-sdk 2.3.1 is fetched if `PICO_SDK_PATH` is not set.

Emulator: clone rp2350js into `build/deps/`, run `npm ci --ignore-scripts` and
`npx tsc -p tsconfig.json --outDir dist/cjs` there, then `node hw/test/emu.js hw/prebuilt/1_smoke.uf2`.

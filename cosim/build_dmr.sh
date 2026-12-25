#!/usr/bin/env bash
# Build the redundant-execution firmware (dmr.c) for either core of any pair:
#   a0.bin a1.bin  Cortex-M33 image for core 0 / core 1      r0.bin r1.bin  Hazard3
# Core 0 runs at 0x20000000, core 1 at 0x20060000; data: coro/xdmr_layout.h.
#   OUT=dir   SMALL=1 short tasks   FINE=1 every call is a coroutine   DEFS=.. extra defines
#   ARM1=-O1  compile the Arm image of core 1 differently (diverse compiling); the frames stay the same
set -euo pipefail
cd "$(dirname "$0")"; O=${OUT:-../build/dmr}; mkdir -p "$O"
D="-DXC_DMR -DXISA_SHARED_BASE=0x20040000u -DXC_TIMER=0x20081ff0u"; [ -n "${FINE:-}" ] || D="$D -DXC_COARSE"; [ -n "${SMALL:-}" ] && D="$D -DXC_SMALL"; D="$D ${DEFS:-}"
ld_script() { cat <<L
ENTRY(_start)
SECTIONS {
  . = $1; .text : { __xc_text_start = .; KEEP(*(.start)) *ta.o(.text*) *tr.o(.text*) __xc_task_end = .; *(.text*) __xc_text_end = .; *(.rodata*) *(.srodata*) *(.data*) *(.sdata*) }
  .bss $2 + 0x5000 (NOLOAD) : { . = ALIGN(4); __bss_start = .; *(.bss*) *(.sbss*) *(COMMON) . = ALIGN(4); __bss_end = .; }
  __stack_top = $2 + 0x7f00;
  .xshared 0x2001e000 : { *(.xshared) }
  /DISCARD/ : { *(.ARM.exidx*) *(.eh_frame*) *(.comment) *(.note*) *(.riscv.attributes) *(.ARM.attributes) }
}
L
}
ld_script 0x20000000 0x20040000 > "$O/0.ld"; ld_script 0x20060000 0x20048000 > "$O/1.ld"
g++ -std=c++20 -O2 -ffp-contract=off $D ../coro/host_ref.cpp -o "$O/host_ref"; "$O/host_ref" > "$O/xc_ref.h"
FE="-std=c++20 -O2 -ffreestanding -fno-exceptions -fno-rtti -ffp-contract=off -Wall -Wextra"
RV="--target=riscv32-none-elf -march=rv32imac_zba_zbb_zbs_zbkb -mabi=ilp32 -msmall-data-limit=0"; AR="--target=thumbv8m.main-none-eabihf -mcpu=cortex-m33 -mfloat-abi=hard"
clang++ --target=riscv32-none-elf -march=rv32imac -mabi=ilp32 $FE $D -S -emit-llvm ../coro/tasks.cpp -o "$O/tasks.ll"
N=$(python3 ../coro/retarget.py "$O/tasks.ll" "$O/tasks_arm.ll" "$O/tasks_rv.ll" | tee "$O/frames.txt" | cut -d' ' -f1)
clang -O2 $AR -ffp-contract=off -c "$O/tasks_arm.ll" -o "$O/ta.o" -Wno-override-module; clang -O2 $RV -ffp-contract=off -c "$O/tasks_rv.ll" -o "$O/tr.o" -Wno-override-module
mkdir -p "$O/1"; clang ${ARM1:--O2} $AR -ffp-contract=off -c "$O/tasks_arm.ll" -o "$O/1/ta.o" -Wno-override-module
C="-O2 -ffreestanding -nostdlib -nostartfiles -ffp-contract=off -Wall -Wextra -Wno-unused-function -I$O $D -DXD_NFN=${N}u -Wl,--no-warnings"
for i in 0 1; do
  T="$O/ta.o"; OPT=""; [ $i = 1 ] && { T="$O/1/ta.o"; [ -z "${ARM1:-}" ] || OPT=-Os; }
  arm-none-eabi-gcc -mcpu=cortex-m33 -mthumb -mfloat-abi=hard -mfpu=fpv5-sp-d16 $C $OPT -DXD_ME=$i -T "$O/$i.ld" start_arm.S ../coro/xswitch.S dmr.c "$T" -o "$O/a$i.elf" -lgcc
  riscv64-unknown-elf-gcc -march=rv32imac_zicsr_zifencei_zba_zbb_zbs_zbkb -mabi=ilp32 $C -DXD_ME=$i -T "$O/$i.ld" start_rv.S ../coro/xswitch.S dmr.c "$O/tr.o" -o "$O/r$i.elf" -lgcc
  X=""; [ $i = 1 ] && X="-R .xshared"              # module data is loaded once, with core 0
  arm-none-eabi-objcopy -O binary $X "$O/a$i.elf" "$O/a$i.bin"; riscv64-unknown-elf-objcopy -O binary $X "$O/r$i.elf" "$O/r$i.bin"
done
for f in a0 a1 r0 r1; do n=arm-none-eabi-nm; [ ${f%?} = r ] && n=riscv64-unknown-elf-nm; $n "$O/$f.elf" | grep ' xc_src$' | cut -c1-8; done | sort -u | wc -l | grep -qx 1 || { echo "module data misplaced"; exit 1; }
# Task functions (not the runtime) in the Arm image, "offset size name", for the mutation experiment.
arm-none-eabi-nm -S "$O/a0.elf" | awk '$3 ~ /[tT]/ && $2 != ""' | sort > "$O/a0.syms"
[ -n "${ARM1:-}" ] || [ "$(arm-none-eabi-nm "$O/a0.elf" | grep ' __xc_task_end' | cut -c4-8)" = "$(arm-none-eabi-nm "$O/a1.elf" | grep ' __xc_task_end' | cut -c4-8 | sed 's/^6/0/')" ] || { echo "task code differs between the Arm images"; exit 1; }
for f in "$O"/*.elf; do u=$(llvm-nm -u "$f" | grep -v " w " || true); [ -z "$u" ] || { echo "undefined in $f:"; echo "$u"; exit 1; }; done
python3 check_tables.py "$O" || exit 1                       # one flipped bit must not turn a code pointer into another valid word
python3 opclass.py "$O"                                       # kinds of Arm instructions, for the decoder-error experiment

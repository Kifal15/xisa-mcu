#!/usr/bin/env bash
# Build the co-simulation firmware. Both images run from SRAM.
#   RVBASE=0x20020000 (default): both cores' code in SRAM0-3
#   RVBASE=0x20060000          : RISC-V code in SRAM4-7
#   LONG=1, REPS=a,b,..        : repetitions of each task
#   COARSE=1                   : only outer recursion levels are coroutines
#   PAIR=1                     : also build firmware for two identical cores
#   PLATFORM=header START_ARM= START_RV= : build for other hardware (see hw/build.sh)
set -euo pipefail
cd "$(dirname "$0")"; O=${OUT:-../build/cosim}; mkdir -p $O; RVBASE=${RVBASE:-0x20020000}
START_ARM=${START_ARM:-start_arm.S}; START_RV=${START_RV:-start_rv.S}
if [ -n "${PLATFORM:-}" ]; then T="-DXC_PLATFORM=\"$PLATFORM\""; else T=-DXC_TIMER=0x20081ff0u; fi
D="-DXISA_SHARED_BASE=0x20040000u $T -DXS_QUANTUM=${QUANTUM:-100000}u"; [ -n "${LONG:-}" ] && D="$D -DXC_LONG"; [ -n "${COARSE:-}" ] && D="$D -DXC_COARSE"; [ -n "${REPS:-}" ] && D="$D -DXC_REPSET=$REPS"; D="$D ${DEFS:-}"
ld_script() { cat <<L
ENTRY(_start)
SECTIONS {
  . = $1; .text : { __xc_text_start = .; KEEP(*(.start)) *(.text*) __xc_text_end = .; *(.rodata*) *(.srodata*) *(.data*) *(.sdata*) *(.vectors) }
  .bss (NOLOAD) : { . = ALIGN(4); __bss_start = .; *(.bss*) *(.sbss*) *(COMMON) . = ALIGN(4); __bss_end = .; }
  __stack_top = $1 + 0x1df00;
  .xshared 0x2001e000 : { *(.xshared) }
  /DISCARD/ : { *(.ARM.exidx*) *(.eh_frame*) *(.comment) *(.note*) *(.riscv.attributes) *(.ARM.attributes) }
}
L
}
ld_script 0x20000000 > $O/arm.ld; ld_script $RVBASE > $O/rv.ld
g++ -std=c++20 -O2 -ffp-contract=off $D ../coro/host_ref.cpp -o $O/host_ref; $O/host_ref > $O/xc_ref.h
FE="-std=c++20 -O2 -ffreestanding -fno-exceptions -fno-rtti -ffp-contract=off -Wall -Wextra"
RV="--target=riscv32-none-elf -march=rv32imac_zba_zbb_zbs_zbkb -mabi=ilp32 -msmall-data-limit=0"; AR="--target=thumbv8m.main-none-eabihf -mcpu=cortex-m33 -mfloat-abi=hard"
clang++ --target=riscv32-none-elf -march=rv32imac -mabi=ilp32 $FE $D -S -emit-llvm ../coro/tasks.cpp -o $O/tasks.ll
python3 ../coro/retarget.py $O/tasks.ll $O/tasks_arm.ll $O/tasks_rv.ll > /dev/null
clang -O2 $AR -ffp-contract=off -c $O/tasks_arm.ll -o $O/ta.o -Wno-override-module; clang -O2 $RV -ffp-contract=off -c $O/tasks_rv.ll -o $O/tr.o -Wno-override-module
C="-O2 -ffreestanding -nostdlib -nostartfiles -ffp-contract=off -Wall -Wextra -Wno-unused-function -I$O $D -Wl,--no-warnings"
arm-none-eabi-gcc -mcpu=cortex-m33 -mthumb -mfloat-abi=hard -mfpu=fpv5-sp-d16 $C -T $O/arm.ld $START_ARM ../coro/xswitch.S fw.c $O/ta.o -o $O/arm.elf -lgcc
riscv64-unknown-elf-gcc -march=rv32imac_zicsr_zifencei_zba_zbb_zbs_zbkb -mabi=ilp32 $C -T $O/rv.ld $START_RV ../coro/xswitch.S fw.c $O/tr.o -o $O/rv.elf -lgcc
arm-none-eabi-objcopy -O binary $O/arm.elf $O/arm.bin; riscv64-unknown-elf-objcopy -O binary -R .xshared $O/rv.elf $O/rv.bin
# Pairs of identical cores running the same tasks as ordinary functions. On Arm clang
# keeps a frame pointer by default, which costs up to 11% in small recursive functions
# but happens to help elsewhere. (The coroutine build has none on either ISA.) The Arm
# image holds both variants and the firmware uses the faster one for each task.
if [ -n "${PAIR:-}" ]; then
  clang++ $AR $FE $D -DXC_PLAIN -c ../coro/tasks.cpp -o $O/pa.o; clang++ $RV $FE $D -DXC_PLAIN -c ../coro/tasks.cpp -o $O/pr.o
  clang++ $AR $FE $D -DXC_PLAIN -fomit-frame-pointer -c ../coro/tasks.cpp -o $O/pa2.o
  arm-none-eabi-objcopy --redefine-sym xc_plain_run=xc_plain_run2 $O/pa2.o; arm-none-eabi-objcopy --keep-global-symbol=xc_plain_run2 $O/pa2.o
  for i in 0 1; do [ $i = 0 ] && L=$O/arm.ld || L=$O/rv.ld
    arm-none-eabi-gcc -mcpu=cortex-m33 -mthumb -mfloat-abi=hard -mfpu=fpv5-sp-d16 $C -DME=$i -DPAIR_TWO -T $L $START_ARM pair.c $O/pa.o $O/pa2.o -o $O/aa$i.elf -lgcc
    riscv64-unknown-elf-gcc -march=rv32imac_zicsr_zifencei_zba_zbb_zbs_zbkb -mabi=ilp32 $C -DME=$i -T $L $START_RV pair.c $O/pr.o -o $O/rr$i.elf -lgcc
    arm-none-eabi-objcopy -O binary -R .xshared $O/aa$i.elf $O/aa$i.bin; riscv64-unknown-elf-objcopy -O binary -R .xshared $O/rr$i.elf $O/rr$i.bin
  done
fi
A=$(arm-none-eabi-nm $O/arm.elf | grep ' xc_src$' | cut -c1-8); R=$(riscv64-unknown-elf-nm $O/rv.elf | grep ' xc_src$' | cut -c1-8); [ -n "$A" ] && [ "$A" = "$R" ] || { echo "module data misplaced"; exit 1; }
# --no-warnings also hides undefined symbols, so look for them here
for f in $O/*.elf; do u=$(llvm-nm -u $f | grep -v " w " || true); [ -z "$u" ] || { echo "undefined in $f:"; echo "$u"; exit 1; }; done

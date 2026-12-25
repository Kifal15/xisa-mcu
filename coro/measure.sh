#!/usr/bin/env bash
# Measure every task on both timing models: plain functions vs coroutines, and
# migration cost. Needs H3TB (Hazard3 RTL) and PICOEM_RUN (Cortex-M33 model).
# DEFS=-DXC_COARSE measures the coarse build. The coroutine rows are uninterrupted
# runs; the later columns come from a second run that stops at every suspension.
set -euo pipefail
cd "$(dirname "$0")"; bash ./build.sh >/dev/null 2>&1; O=../build/coro/cyc; mkdir -p $O; B=../bench
RA=rv32imac_zicsr_zifencei_zba_zbb_zbs_zbkb
for t in h3tb picoem; do sed -e 's/\*(\.text \.text\.\*)/__xc_text_start = .; *(.text .text.*) __xc_text_end = .;/' -e 's/\*(\.rodata /*(.xshared) *(.rodata /' $B/ld/$t.ld > $O/$t.ld; done
FE="-std=c++20 -O2 -ffreestanding -fno-exceptions -fno-rtti -ffp-contract=off"
AF="--target=thumbv8m.main-none-eabihf -mcpu=cortex-m33 -mfloat-abi=hard"; RF="--target=riscv32-none-elf -march=rv32imac_zba_zbb_zbs_zbkb -mabi=ilp32 -msmall-data-limit=0"
clang -O2 $AF -ffp-contract=off -c ../build/coro/tasks_arm.ll -o $O/co_arm.o -Wno-override-module
clang -O2 $RF -ffp-contract=off -c ../build/coro/tasks_rv.ll -o $O/co_rv.o -Wno-override-module
clang++ $AF $FE -DXC_PLAIN -c tasks.cpp -o $O/pl_arm.o; clang++ $AF $FE -fomit-frame-pointer -DXC_PLAIN -c tasks.cpp -o $O/pn_arm.o; clang++ $RF $FE -DXC_PLAIN -c tasks.cpp -o $O/pl_rv.o
C="-O2 -ffp-contract=off -nostartfiles -Wl,--gc-sections,--no-warnings -I$B/common -I../third_party/embench-iot/support"
# pl plain functions, pn the same without a frame pointer (clang keeps one on Arm only), co coroutines
echo "isa build kind cycles result steps worst rel100 acq100 fix100 depth arena result_mig empty100"
for k in 0 1 2 3 4 5; do for v in pl pn co; do
  D="-DKIND=$k"; [ $v = co ] || D="$D -DXC_PLAIN"
  if [ $v != pn ]; then
    riscv64-unknown-elf-gcc -march=$RA -mabi=ilp32 --specs=picolibc.specs -DPLAT_H3TB $D $C -T $O/h3tb.ld cycles_main.c xswitch.S $O/${v}_rv.o $B/common/board.c $B/common/crt0_rv.S -o $O/rv_$v$k.elf -lgcc 2>/dev/null
    riscv64-unknown-elf-objcopy -O binary $O/rv_$v$k.elf $O/rv_$v$k.bin
    l=$("$H3TB" --bin $O/rv_$v$k.bin --cycles 200000000 | grep '^XB'); echo "rv $v $k $(for w in ${l#*ok=? }; do printf '%d ' $w; done)"
  fi
  arm-none-eabi-gcc -mcpu=cortex-m33 -mthumb -mfloat-abi=hard -mfpu=fpv5-sp-d16 --specs=nano.specs -DPLAT_PICOEM_ARM $D $C -T $O/picoem.ld cycles_main.c xswitch.S $O/${v}_arm.o $B/common/board.c $B/common/crt0_arm.S -o $O/arm_$v$k.elf -lgcc 2>/dev/null
  arm-none-eabi-objcopy -O binary $O/arm_$v$k.elf $O/arm_$v$k.bin
  l=$("$PICOEM_RUN" arm $O/arm_$v$k.bin); echo "arm $v $k $(echo $l | cut -d' ' -f3-)"
done; done
echo "isa: cycles to enter the trampoline, to drop 1, 8 and 32 native frames"
riscv64-unknown-elf-gcc -march=$RA -mabi=ilp32 --specs=picolibc.specs -DPLAT_H3TB $C -T $O/h3tb.ld drop_cost.c xswitch.S $O/co_rv.o $B/common/board.c $B/common/crt0_rv.S -o $O/drop_rv.elf -lgcc 2>/dev/null
arm-none-eabi-gcc -mcpu=cortex-m33 -mthumb -mfloat-abi=hard -mfpu=fpv5-sp-d16 --specs=nano.specs -DPLAT_PICOEM_ARM $C -T $O/picoem.ld drop_cost.c xswitch.S $O/co_arm.o $B/common/board.c $B/common/crt0_arm.S -o $O/drop_arm.elf -lgcc 2>/dev/null
riscv64-unknown-elf-objcopy -O binary $O/drop_rv.elf $O/drop_rv.bin; arm-none-eabi-objcopy -O binary $O/drop_arm.elf $O/drop_arm.bin
l=$("$H3TB" --bin $O/drop_rv.bin --cycles 200000000 | grep '^XB'); echo "rv drop $(for w in ${l#*ok=? }; do printf '%d ' $w; done)"
l=$("$PICOEM_RUN" arm $O/drop_arm.bin); echo "arm drop $(echo $l | cut -d' ' -f3-)"

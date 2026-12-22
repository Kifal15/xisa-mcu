#!/usr/bin/env bash
# Cycles for one scheduling decision (lock + plan + unlock) with 2, 4, 6 and 8
# live tasks: average and worst of 64 random states. Needs H3TB and PICOEM_RUN.
set -euo pipefail
cd "$(dirname "$0")"; O=../build/coro/cyc; mkdir -p $O; B=../bench; C="-O2 -nostartfiles -Wl,--gc-sections,--no-warnings -I$B/common -I../third_party/embench-iot/support"
riscv64-unknown-elf-gcc -march=rv32imac_zicsr_zifencei_zba_zbb_zbs_zbkb -mabi=ilp32 --specs=picolibc.specs -DPLAT_H3TB $C -T $B/ld/h3tb.ld sched_cost.c $B/common/board.c $B/common/crt0_rv.S -o $O/sc_rv.elf -lgcc
arm-none-eabi-gcc -mcpu=cortex-m33 -mthumb -mfloat-abi=hard -mfpu=fpv5-sp-d16 --specs=nano.specs -DPLAT_PICOEM_ARM $C -T $B/ld/picoem.ld sched_cost.c $B/common/board.c $B/common/crt0_arm.S -o $O/sc_arm.elf -lgcc 2>/dev/null
riscv64-unknown-elf-objcopy -O binary $O/sc_rv.elf $O/sc_rv.bin; arm-none-eabi-objcopy -O binary $O/sc_arm.elf $O/sc_arm.bin
echo "core avg2 worst2 avg4 worst4 avg6 worst6 avg8 worst8"
l=$("$H3TB" --bin $O/sc_rv.bin --cycles 200000000 | grep '^XB'); echo "rv $(for w in ${l#*ok=? }; do printf '%d ' $w; done)"
l=$("$PICOEM_RUN" arm $O/sc_arm.bin); echo "arm $(echo $l | cut -d' ' -f3-)"

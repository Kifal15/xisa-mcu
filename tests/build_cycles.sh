#!/usr/bin/env bash
# Build tests/xrt_cycles.c for the Hazard3 RTL testbench (full RP2350 RV ISA)
# and for the picoem Cortex-M33 model.
set -euo pipefail
cd "$(dirname "$0")/.."
B=bench; O=bench/out/xrt; mkdir -p $O
COMMON="-O2 -ffp-contract=off -nostartfiles -Wl,--gc-sections -I$B/common -Ithird_party/embench-iot/support"
riscv64-unknown-elf-gcc -march=rv32imac_zicsr_zifencei_zba_zbb_zbs_zbkb -mabi=ilp32 --specs=picolibc.specs \
  -DPLAT_H3TB -DXISA_SHARED_BASE=0x80080000u $COMMON -T $B/ld/h3tb.ld \
  tests/xrt_cycles.c shared/xrt.c $B/common/board.c $B/common/crt0_rv.S -o $O/h3tb.elf -lgcc
riscv64-unknown-elf-objcopy -O binary $O/h3tb.elf $O/h3tb.bin
arm-none-eabi-gcc -mcpu=cortex-m33 -mthumb -mfloat-abi=hard -mfpu=fpv5-sp-d16 --specs=nano.specs \
  -DPLAT_PICOEM_ARM -DXISA_SHARED_BASE=0x20040000u $COMMON -T $B/ld/picoem.ld \
  tests/xrt_cycles.c shared/xrt.c $B/common/board.c $B/common/crt0_arm.S -o $O/picoem_arm.elf -lgcc
arm-none-eabi-objcopy -O binary $O/picoem_arm.elf $O/picoem_arm.bin

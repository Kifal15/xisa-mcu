#!/usr/bin/env bash
# One IR module -> two backends -> two images that can resume each other's frames.
set -euo pipefail
cd "$(dirname "$0")"; O=../build/coro; mkdir -p $O
RVARCH=${RVARCH:-rv32imac}           # Renode 1.15.3 mis-emulates Zbb rol/ror, so plain RV32IMAC here
FE="-std=c++20 -O2 -ffreestanding -fno-exceptions -fno-rtti -ffp-contract=off -Wall -Wextra ${DEFS:-}"          # DEFS=-DXC_COARSE: see tasks.cpp
g++ -std=c++20 -O2 -ffp-contract=off host_ref.cpp -o $O/host_ref
$O/host_ref > $O/xc_ref.h
clang++ --target=riscv32-none-elf -march=rv32imac -mabi=ilp32 $FE -S -emit-llvm tasks.cpp -o $O/tasks.ll
python3 retarget.py $O/tasks.ll $O/tasks_arm.ll $O/tasks_rv.ll
clang -O2 -mcpu=cortex-m33 --target=thumbv8m.main-none-eabihf -mfloat-abi=hard -ffp-contract=off -c $O/tasks_arm.ll -o $O/tasks_arm.o -Wno-override-module
clang -O2 --target=riscv32-none-elf -march=$RVARCH -mabi=ilp32 -msmall-data-limit=0 -ffp-contract=off -c $O/tasks_rv.ll -o $O/tasks_rv.o -Wno-override-module
GC="-O2 -g -ffreestanding -nostdlib -nostartfiles -ffp-contract=off -Wall -Wextra -I$O"
arm-none-eabi-gcc -mcpu=cortex-m33 -mthumb -mfloat-abi=hard -mfpu=fpv5-sp-d16 $GC -T link_arm.ld ../arm/start.c arm_main.c xswitch.S $O/tasks_arm.o -o $O/arm.elf -lgcc
riscv64-unknown-elf-gcc -march=rv32imac_zicsr_zifencei -mabi=ilp32 $GC -T link_rv.ld ../riscv/start.S rv_main.c xswitch.S $O/tasks_rv.o -o $O/riscv.elf -lgcc
python3 xcheck.py $O/arm.elf $O/riscv.elf

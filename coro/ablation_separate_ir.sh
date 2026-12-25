#!/usr/bin/env bash
# Negative control: lower each image from its OWN front-end IR instead of one
# shared module. Frame layouts then differ and migration must break.
set -uo pipefail
cd "$(dirname "$0")"; bash ./build.sh >/dev/null 2>&1; O=../build/coro
FE="-std=c++20 -O2 -ffreestanding -fno-exceptions -fno-rtti -ffp-contract=off"
clang++ --target=thumbv8m.main-none-eabihf -mcpu=cortex-m33 $FE -S -emit-llvm tasks.cpp -o $O/sep.ll
python3 retarget.py $O/sep.ll $O/sep_arm.ll $O/sep_unused.ll >/dev/null
frames() { grep -oE '^%[^ ]*Frame = type .*' "$1" | sort; }
frames $O/tasks.ll > $O/fa; frames $O/sep.ll > $O/fb
echo "functions whose frame layout differs between separate front-ends: $(diff $O/fa $O/fb | grep -c '^<') of $(wc -l < $O/fa)"
clang -O2 -mcpu=cortex-m33 --target=thumbv8m.main-none-eabihf -mfloat-abi=hard -ffp-contract=off -c $O/sep_arm.ll -o $O/tasks_arm.o -Wno-override-module
arm-none-eabi-gcc -mcpu=cortex-m33 -mthumb -mfloat-abi=hard -mfpu=fpv5-sp-d16 -O2 -ffreestanding -nostdlib -nostartfiles -I$O -T link_arm.ld ../arm/start.c arm_main.c xswitch.S $O/tasks_arm.o -o $O/arm.elf -lgcc 2>/dev/null
SIM_SECONDS=2 bash ./run_sim.sh

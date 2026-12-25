#!/usr/bin/env bash
# Build the four UF2 files of the hardware kit into hw/prebuilt/.
#   PICO_SDK_PATH   pico-sdk 2.3.1 with lib/tinyusb (default: cloned into build/deps)
#   RISCV_GCC_DIR   bin directory of a RISC-V GCC with newlib, for the RISC-V host program
#                   (the payloads use riscv64-unknown-elf-gcc, like the co-simulator)
#   picotool        found by the SDK, or built by it (needs no libusb with PICOTOOL_NO_LIBUSB=1)
# The payloads come from cosim/build.sh with another platform header and start-up file:
# same sources, same compilers, same flags, same addresses as in the co-simulator.
set -euo pipefail
cd "$(dirname "$0")"; ROOT=$(realpath ..); B=$ROOT/build/hw; G=$B/gen; mkdir -p "$G" prebuilt ../build/deps
export PICO_SDK_PATH=${PICO_SDK_PATH:-$ROOT/build/deps/pico-sdk}
[ -f "$PICO_SDK_PATH/pico_sdk_init.cmake" ] || git clone -q --depth 1 -b 2.3.1 https://github.com/raspberrypi/pico-sdk.git "$PICO_SDK_PATH"
[ -f "$PICO_SDK_PATH/lib/tinyusb/README.rst" ] || git -C "$PICO_SDK_PATH" submodule update -q --init --depth 1 lib/tinyusb

HW="PLATFORM=../hw/payload/plat_rp2350.h START_ARM=../hw/payload/start_arm.S START_RV=../hw/payload/start_rv.S RVBASE=0x20060000 LONG=1"
quiet() { "$@" > "$B/log.txt" 2>&1 || { grep -iE -A4 "error|failed|undefined" "$B/log.txt" | cut -c1-300 | head -40; echo "see $B/log.txt"; exit 1; }; }
# 1. Payloads. Same settings as cosim/run_all.sh: fine_banks, base_q100, and the 26 random workloads.
quiet env OUT=$B/fine $HW bash ../cosim/build.sh
C="COARSE=1 PAIR=1"; O="-DFW_SCHED_ONLY -DFW_ONEPASS"; W=40,5,10,11,4,2
quiet env OUT=$B/base $HW $C REPS=$W DEFS="$O -DXC_REPS_RUNTIME" bash ../cosim/build.sh
# One pair of images serves all workloads: only the repetitions and the reference results change.
patch_of() { g++ -std=c++20 -O2 -ffp-contract=off -DXC_LONG -DXC_COARSE -DXC_REPSET=$2 ../coro/host_ref.cpp -o "$B/ref"
             { echo "_ZL7xc_reps ${2//,/ }"; echo "xc_ref $("$B/ref" | grep -o '0x[0-9a-f]*' | tr '\n' ' ')"; } > "$B/$1.patch"; }
MIXES=${MIXES:-../results/raw/cosim/mixes.txt}
while read -r n reps rr; do patch_of $n $reps; done < "$MIXES"
AF="-mcpu=cortex-m33 -mthumb -mfloat-abi=hard -mfpu=fpv5-sp-d16"; RF="-march=rv32imac_zicsr_zifencei_zba_zbb_zbs_zbkb -mabi=ilp32"
CF="-O2 -ffreestanding -nostdlib -nostartfiles -Wall -Wextra -Wno-unused-function -DXISA_SHARED_BASE=0x20040000u -DXC_PLATFORM=\"../hw/payload/plat_rp2350.h\" -Wl,--no-warnings"
sed 's/0x20000000/0x20008000/; s/\*(.xshared)//' $B/base/arm.ld > $B/micro.ld
quiet arm-none-eabi-gcc $AF $CF -T $B/base/arm.ld payload/start_arm.S payload/smoke.c -o $B/smoke_arm.elf -lgcc
quiet riscv64-unknown-elf-gcc $RF $CF -T $B/base/rv.ld payload/start_rv.S payload/smoke.c -o $B/smoke_rv.elf -lgcc
quiet arm-none-eabi-gcc $AF $CF -T $B/micro.ld payload/start_arm.S payload/micro.c -o $B/micro.elf -lgcc
# The module data must be at one address in both images, as in the co-simulator.
[ "$(arm-none-eabi-nm $B/fine/arm.elf | grep ' xc_src$')" = "$(riscv64-unknown-elf-nm $B/fine/rv.elf | grep ' xc_src$')" ]

# 2. Tables for the host program.
am="fine_banks:$B/fine/arm.elf:$B/fine/rv.elf base_q100_am:$B/base/arm.elf:$B/base/rv.elf"; aa="micro:$B/micro.elf base_q100_aa:$B/base/aa0.elf:$B/base/aa1.elf"; rrs="base_q100_rr:$B/base/rr0.elf:$B/base/rr1.elf"
while read -r n reps rr; do am="$am ${n}_am:$B/base/arm.elf:$B/base/rv.elf:$B/$n.patch"; aa="$aa ${n}_aa:$B/base/aa0.elf:$B/base/aa1.elf:$B/$n.patch"
  [ -z "$rr" ] || rrs="$rrs ${n}_rr:$B/base/rr0.elf:$B/base/rr1.elf:$B/$n.patch"; done < "$MIXES"
python3 pack.py $G/1_smoke.c 1_smoke smoke:$B/smoke_arm.elf:$B/smoke_rv.elf
python3 pack.py $G/2_mixed.c 2_mixed $am; python3 pack.py $G/3_arm_arm.c 3_arm_arm $aa; python3 pack.py $G/4_riscv_riscv.c 4_riscv_riscv $rrs

# 3. Host programs and UF2 files.
for P in rp2350-arm-s rp2350-riscv; do T=(); [ $P = rp2350-riscv ] && [ -n "${RISCV_GCC_DIR:-}" ] && T=(-DPICO_TOOLCHAIN_PATH="$RISCV_GCC_DIR")
  quiet cmake -S . -B $B/$P -G Ninja -DCMAKE_BUILD_TYPE=Release -DPICO_BOARD=pico2 -DPICO_PLATFORM=$P -DGEN=$G "${T[@]}" ${CMAKE_ARGS:-}
  quiet cmake --build $B/$P -j ${JOBS:-2}; done
cp $B/rp2350-arm-s/{1_smoke,2_mixed,3_arm_arm}.uf2 $B/rp2350-riscv/4_riscv_riscv.uf2 prebuilt/; ls -l prebuilt

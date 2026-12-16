#!/usr/bin/env bash
# Calibration of the Hazard3 RTL setup against the published RP2350 figure
# (Hazard3 README: 4.15 CoreMark/MHz, GCC 15, rv32ima_zicsr_zifencei_zba_zbb_zbkb_zbs).
# Needs xPack riscv-none-elf-gcc 15 in $RVGCC15 (path to the gcc binary).
set -euo pipefail
cd "$(dirname "$0")"
G="${RVGCC15:?path to riscv-none-elf-gcc 15.x}"; OC="${G%gcc}objcopy"
TB="${H3TB:?path to tb-rp2350}"
C=../third_party/coremark; O=out/calib; mkdir -p $O
cat > $O/libstub.c <<'X'
#include <stddef.h>
void *memset(void *d, int c, size_t n) { unsigned char *p = d; while (n--) *p++ = (unsigned char)c; return d; }
void *memcpy(void *d, const void *s, size_t n) { unsigned char *a = d; const unsigned char *b = s; while (n--) *a++ = *b++; return d; }
X
"$G" -march=rv32ima_zicsr_zifencei_zba_zbb_zbkb_zbs -mabi=ilp32 -DPLAT_H3TB -mbranch-cost=1 -O3 \
  -funroll-all-loops --param max-inline-insns-auto=200 -finline-limit=10000 -fno-code-hoisting \
  -fno-if-conversion2 -fno-tree-loop-distribute-patterns -DITERATIONS=10 -DPERFORMANCE_RUN=1 '-DFLAGS_STR="calib"' \
  -Icoremark -I$C -I../third_party/embench-iot/support -Icommon -nostartfiles -nostdlib -Wl,--gc-sections \
  -T ld/h3tb.ld $C/core_list_join.c $C/core_main.c $C/core_matrix.c $C/core_state.c $C/core_util.c \
  coremark/core_portme.c common/board.c common/crt0_rv.S $O/libstub.c -o $O/cm15.elf -lgcc 2>/dev/null
"$OC" -O binary $O/cm15.elf $O/cm15.bin
line=$("$TB" --bin $O/cm15.bin --cycles 100000000 | grep '^XB')
cyc=$((16#$(echo "$line" | sed -E 's/.*cycles=0x([0-9a-f]+).*/\1/')))
echo "$line"
python3 -c "print(f'CoreMark/MHz = {10e6/$cyc:.3f} (published RP2350 Hazard3: 4.15)')"

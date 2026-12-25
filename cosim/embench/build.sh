#!/usr/bin/env bash
# Build co-simulation images whose tasks are Embench-IoT 1.0 programs.
#   usage: OUT=dir EMB="crc32:40 cubic:2 ..." build.sh      program:repetitions, up to 8
#   RVBASE, QUANTUM, DEFS : as in cosim/build.sh
#   PAIR=1                : also build two identical cores running the same programs as ordinary functions
#   PRIVATE=1             : identical cores keep each program's variables next to their own code
set -euo pipefail
cd "$(dirname "$0")"; O=$(realpath -m "${OUT:?}"); P=${EMB_CACHE:-../../build/embprog}; mkdir -p $O $P; P=$(realpath $P)
SRC=$(realpath ../../third_party/embench-iot); RVBASE=${RVBASE:-0x20060000}; DATA=0x20048000
read -ra L <<< "$EMB"; N=${#L[@]}
FE="-O2 -ffp-contract=off -fno-builtin-printf -Xclang -mlong-double-64 -nostdinc -isystem $(clang -print-resource-dir)/include -Iinclude -I$SRC/support -I$SRC/src -w"
RV="--target=riscv32-none-elf -march=rv32imac_zba_zbb_zbs_zbkb -mabi=ilp32 -msmall-data-limit=0"; AR="--target=thumbv8m.main-none-eabihf -mcpu=cortex-m33 -mfloat-abi=hard"
NEUTRAL="--target=riscv32-none-elf -march=rv32imac -mabi=ilp32 -msmall-data-limit=0"      # front end of the shared IR, as in cosim/build.sh
CXX="-std=c++20 -O2 -ffreestanding -fno-exceptions -fno-rtti -ffp-contract=off -Wall -Wextra -Wno-unused-function"
strip='s/ "(target-cpu|target-features|tune-cpu|target-abi)"="[^"]*"//g'

# 1. Programs, each source file compiled by itself, once per variant, and reused by every workload.
files() { case $1 in cubic|picojpeg) echo 0 1 lib;; qrduino) echo 0 1 2 lib;; *) echo 0 lib;; esac; }
prog() { local p=$1 T=$P/$1 f v; [ $T.ok -nt prog.c ] && [ $T.ok -nt share.py ] && [ $T.ok -nt build.sh ] && return 0; rm -f $T.*
  for f in $(files $p); do local D="-DEMB=$p -DFILE_${p}_$f"
    # migratable: one front end and one optimisation run for both ISAs, data fixed by share.py, then each back end
    clang $NEUTRAL $FE $D -S -emit-llvm prog.c -o $T.$f.ll; python3 share.py $T.$f.ll $T.$f. $p $f
    clang $AR -O2 -ffp-contract=off -Wno-override-module -c $T.$f.arm.ll -o $T.$f.ma.o; clang $RV -O2 -ffp-contract=off -Wno-override-module -c $T.$f.rv.ll -o $T.$f.mr.o
    # ordinary: compiled for each ISA by itself
    # clang keeps a frame pointer on Arm by default; the migratable build has none, so neither has the baseline
    clang $AR $FE $D -DXC_PLAIN -fomit-frame-pointer -c prog.c -o $T.$f.pa.o; clang $RV $FE $D -DXC_PLAIN -c prog.c -o $T.$f.pr.o
    for v in pa pr; do llvm-objcopy --rename-section .data=.xsdata.$p,alloc,load,data --rename-section .bss=.xsbss.$p,alloc $T.$f.$v.o; done
  done > $T.data.txt
  # give every global name of the program a prefix, so that programs can be linked together
  for v in ma mr pa pr; do llvm-nm --defined-only --extern-only -j -A $T.*.$v.o | sed 's/.*: *//' | grep -v "^emb_" | sort -u | sed "s/.*/& emb_${p}_&/" > $T.$v.syms
    for f in $(files $p); do llvm-objcopy --redefine-syms=$T.$v.syms $T.$f.$v.o; done; done
  touch $T.ok; }
SEL=""; k=0; for e in "${L[@]}"; do prog ${e%:*}; SEL="$SEL X($k, ${e%:*}, ${e#*:})"; k=$((k + 1)); done
echo "#define EMB_LIST(X)$SEL" > $O/emb_sel.h

# 2. Expected results from a native run on the host.
if ! [ $P/host.txt -nt prog.c ] || ! [ $P/host.txt -nt host.c ]; then for p in $(cat programs.txt); do
  o=; for f in $(files $p); do gcc -O2 -ffp-contract=off -w -DEMB=$p -DFILE_${p}_$f -DXC_PLAIN -I$SRC/support -I$SRC/src -c prog.c -o $P/host_$f.o; o="$o $P/host_$f.o"; done
  gcc -w -DEMB=$p host.c $o -o $P/host_$p -lm; $P/host_$p; done > $P/host.txt; fi
{ echo "static const int xc_ref[] = {"; for e in "${L[@]}"; do awk -v p=${e%:*} '$1 == p && $3 == "ok" { print "  " $2 ", /* " p " */"; f = 1 } END { exit !f }' $P/host.txt; done; echo "};"; } > $O/xc_ref.h

# 3. Linker scripts. Task data: one address in every image, loaded from a copy inside the image.
ld_script() { local k=0 e p; cat <<S
ENTRY(_start)
SECTIONS {
  . = $1; .text : { __xc_text_start = .; KEEP(*(.start)) *(.text*) __xc_text_end = .; *(.rodata*) *(.srodata*) *(.data*) *(.sdata*) . = ALIGN(8); }
  .tbss : { __tls_base = .; *(.tdata*) *(.tbss*) }
  .xs $2 : AT(ADDR(.text) + SIZEOF(.text)) { __xs_start = .;
S
  for e in "${L[@]}"; do p=${e%:*}; echo "    . = ALIGN(8); __xr$k = .; *(.xsro.$p) . = ALIGN(8); __xd$k = .; *(.xsdata.$p) . = ALIGN(4); __xd${k}_end = .;"; k=$((k + 1)); done
  echo "  }"; echo "  .xsbss ALIGN($2 + SIZEOF(.xs), 8) (NOLOAD) : {"; k=0
  for e in "${L[@]}"; do p=${e%:*}; echo "    . = ALIGN(8); __xb$k = .; *(.xsbss.$p) . = ALIGN(4); __xb${k}_end = .;"; k=$((k + 1)); done
  cat <<S
  __xs_end = .; }
  __xs_load = LOADADDR(.xs);
  .bss ${3:-ADDR(.text) + SIZEOF(.text) + SIZEOF(.xs) + 64} (NOLOAD) : { . = ALIGN(4); __bss_start = .; *(.bss*) *(.sbss*) *(COMMON) . = ALIGN(4); __bss_end = .; }
  __stack_top = $1 + 0x1df00;
  .xshared 0x2001e000 : { *(.xshared) }
  ASSERT(($2 == $DATA ? __bss_end : __xs_end) + 0x3000 < __stack_top, "image too large")
  ASSERT(SIZEOF(.xs) < 0x1000 && SIZEOF(.bss) < 0x1000 || $2 == $DATA, "private placement: data too large")
  ASSERT(__xs_end <= 0x20060000 || $2 != $DATA, "task data too large")
  /DISCARD/ : { *(.ARM.exidx*) *(.ARM.extab*) *(.eh_frame*) *(.comment) *(.note*) *(.riscv.attributes) *(.ARM.attributes) *(.llvm_addrsig) *(.init*) *(.fini*) }
}
S
}
ld_script 0x20000000 $DATA > $O/arm.ld; ld_script $RVBASE $DATA > $O/rv.ld
D="-DXC_EMBENCH -DXC_NTASK=$N -DXISA_SHARED_BASE=0x20040000u -DXC_TIMER=0x20081ff0u -DXS_QUANTUM=${QUANTUM:-100000}u ${DEFS:-}"
C="-O2 -ffreestanding -nostartfiles -ffp-contract=off -Wall -Wextra -Wno-unused-function -I$O $D -Wl,--no-warnings,--no-gc-sections"
AG="arm-none-eabi-gcc -mcpu=cortex-m33 -mthumb -mfloat-abi=hard -mfpu=fpv5-sp-d16"; RG="riscv64-unknown-elf-gcc -march=rv32imac_zicsr_zifencei_zba_zbb_zbs_zbkb -mabi=ilp32 --specs=picolibc.specs"
S=".."; bin() { $1-objcopy -O binary ${4:-} $2 $3; }

# 4. Mixed pair: the coroutines, one IR module for both ISAs as in cosim/build.sh, plus the programs.
objs() { local e; for e in "${L[@]}"; do ls $P/${e%:*}.*.$1.o; done; }
clang++ $NEUTRAL $CXX $D -I$O -S -emit-llvm tasks.cpp -o $O/tasks.ll
python3 ../../coro/retarget.py $O/tasks.ll $O/tasks_arm.ll $O/tasks_rv.ll > $O/retarget.txt
clang -O2 $AR -ffp-contract=off -c $O/tasks_arm.ll -o $O/ta.o -Wno-override-module; clang -O2 $RV -ffp-contract=off -c $O/tasks_rv.ll -o $O/tr.o -Wno-override-module
$AG $C -T $O/arm.ld $S/start_arm.S $S/../coro/xswitch.S $S/fw.c $O/ta.o $(objs ma) -o $O/arm.elf -lm -lc -lgcc; $RG $C -T $O/rv.ld $S/start_rv.S $S/../coro/xswitch.S $S/fw.c $O/tr.o $(objs mr) -o $O/rv.elf -lm -lc -lgcc
bin arm-none-eabi $O/arm.elf $O/arm.bin; bin riscv64-unknown-elf $O/rv.elf $O/rv.bin "-R .xshared -R .xs"
python3 xcheck_data.py $O/arm.elf $O/rv.elf > $O/data_check.txt || { cat $O/data_check.txt; exit 1; }

# 5. Two identical cores.
if [ -n "${PAIR:-}" ]; then
  for i in 0 1; do [ $i = 0 ] && B=0x20000000 || B=$RVBASE
    if [ -n "${PRIVATE:-}" ]; then E="ADDR(.text) + SIZEOF(.text)"; ld_script $B "$E + 0x2000" "$E + 0x1000" > $O/pair$i.ld; else ld_script $B $DATA > $O/pair$i.ld; fi
    $AG $C -DXC_PLAIN -DME=$i -T $O/pair$i.ld $S/start_arm.S $S/pair.c $(objs pa) -o $O/aa$i.elf -lm -lc -lgcc
    $RG $C -DXC_PLAIN -DME=$i -T $O/pair$i.ld $S/start_rv.S $S/pair.c $(objs pr) -o $O/rr$i.elf -lm -lc -lgcc
    bin arm-none-eabi $O/aa$i.elf $O/aa$i.bin "-R .xshared"; bin riscv64-unknown-elf $O/rr$i.elf $O/rr$i.bin "-R .xshared"
  done
fi
# --no-warnings also hides undefined symbols, so look for them here
for f in $O/*.elf; do u=$(llvm-nm -u $f | grep -v " w " || true); [ -z "$u" ] || { echo "undefined in $f:"; echo "$u"; exit 1; }; done

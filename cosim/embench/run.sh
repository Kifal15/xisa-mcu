#!/usr/bin/env bash
# Embench experiments, one simulation at a time, about 2 hours in total. Finished logs are kept, so the
# script can be stopped and started again. usage: run.sh [seconds]   stop starting new runs after that time
set -uo pipefail
cd "$(dirname "$0")"; X=$(realpath "${XCOSIM:-../xcosim}"); R=$(realpath -m ../../results/raw/embench_cosim); B=$(realpath -m ../../build); mkdir -p $R $B; END=$((SECONDS + ${1:-1000000}))
done_() { grep -qsE "ALL OK|PAIR OK" $R/$1.txt; }
# sim log pair image-directory options: am = mixed pair, aa / rr = identical pairs
sim() { done_ $1 && return 0; [ $SECONDS -lt $END ] || { echo "time is up before $1"; exit 3; }
  local i=$2; [ $i = am ] && set -- $1 am $3/arm.bin $3/rv.bin "${@:4}" || set -- $1 $i $3/${i}0.bin $3/${i}1.bin "${@:4}"
  nice -n 5 $X $2 $3 $4 0x20060000 900000000 "${@:5}" > $R/$1.tmp 2>&1; mv $R/$1.tmp $R/$1.txt; done_ $1 && echo "$1 ok" || { echo "$1 FAILED"; tail -5 $R/$1.txt; }; }
build() { local d=$1 e=$2; shift 2; [ "$(cat $B/$d/ok 2>/dev/null)" = "$e $*" ] && return 0; env OUT=$B/$d EMB="$e" "$@" bash ./build.sh > $B/$d.log 2>&1 && echo "$e $*" > $B/$d/ok || { echo "build $d failed"; tail -3 $B/$d.log; exit 1; }; }
all_done() { local x; for x in "$@"; do done_ $x || return 1; done; }

# 1. All 19 programs: each core alone, a migration at every safe point, random migration, schedulers. At every safe
#    point the state is searched for code addresses. The identical pairs also give the time per iteration.
i=0; while read -r e; do i=$((i + 1)); all_done correct${i}_{mixed,mixed_ideal,aa,rr,aa_ideal,rr_ideal} && continue; echo "$e" | tr ' ' '\n' > $R/correct${i}_programs.txt
  build emb_correct$i "$e" PAIR=1 DEFS="-DFW_SCAN -DFW_FIRST_POLICY=1"; sim correct${i}_mixed am $B/emb_correct$i --banks
  for p in aa rr; do sim correct${i}_$p $p $B/emb_correct$i --banks; done
  for p in aa rr; do sim correct${i}_${p}_ideal $p $B/emb_correct$i; done; sim correct${i}_mixed_ideal am $B/emb_correct$i; done <<L
mont64:12 crc32:12 cubic:1 edn:6 huffbench:3 matmult:4
minver:100 nbody:1 aes:6 sha256:16 nsichneu:40 picojpeg:1
qrduino:1 sglib:4 slre:12 st:2 statemate:80 ud:40
wikisort:1 picojpeg:1 st:1
L

# 2. Random workloads.
[ -s $R/mixes.txt ] || python3 mixes.py $R > $R/mixes.txt
O="-DFW_SCHED_ONLY -DFW_ONEPASS -DFW_FIRST_POLICY=1"
while read -r n e; do rr=${e##* }; e=${e% *}; [ $rr = rr ] && P="aa rr" || P=aa
  L=${n}_am; for p in $P; do L="$L ${n}_$p private_${n}_$p"; done; all_done $L && continue
  build emb_$n "$e" PAIR=1 DEFS="$O"; sim ${n}_am am $B/emb_$n --banks; for p in $P; do sim ${n}_$p $p $B/emb_$n --banks; done
  # sensitivity: identical pairs with each core's data in its own banks
  build embp_$n "$e" PAIR=1 PRIVATE=1 DEFS="$O"; for p in $P; do sim private_${n}_$p $p $B/embp_$n --banks; done
  rm -rf $B/emb_$n/*.ll $B/embp_$n/*.ll; done < $R/mixes.txt

echo "all runs finished"

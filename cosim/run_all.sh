#!/usr/bin/env bash
# All co-simulation experiments. Two runs at a time; about 45 minutes.
# Usage: run_all.sh [name-prefix ...]   (default: everything)
set -euo pipefail
cd "$(dirname "$0")"; X=$(realpath "${XCOSIM:-./xcosim}"); R=${RESULTS:-../results/raw/cosim}; mkdir -p "$R" ../build
jobs=$(mktemp); SEL=("$@")
want() { [ ${#SEL[@]} = 0 ] && return 0; for p in "${SEL[@]}"; do [[ $1 == $p* ]] && return 0; done; return 1; }
b() { local n=$1; want $n || return 0; shift; env OUT=../build/cs_$n LONG=1 "$@" bash ./build.sh > /dev/null 2>&1; }
job() { local n=$1 pair=$2 out=$3 base=$4; want $n || return 0; shift 4; local i=arm.bin j=rv.bin; [ $pair = am ] || { i=${pair}0.bin; j=${pair}1.bin; }
        grep -qsE "ALL OK|PAIR OK" "$R/$out.txt" && return 0               # finished earlier: delete the log to repeat it
        echo "$X $pair ../build/cs_$n/$i ../build/cs_$n/$j $base 900000000 $* > $R/$out.txt 2>&1" >> "$jobs"; }

# 1. Correctness and latency: recursion down to the last level is coroutines, and
#    tasks migrate at every suspension.
b fine_short LONG=;                                   job fine_short am fine_short 0x20020000      # single-core cycles, to compare with coro/measure.sh
b fine_ideal DEFS=-DFW_CURVES;                       job fine_ideal am fine_ideal 0x20020000
b fine_banks RVBASE=0x20060000;                      job fine_banks am fine_banks 0x20060000 --banks

# 2. Scheduling: only the outer recursion levels are coroutines.
C="COARSE=1 PAIR=1"; W=REPS=40,5,10,11,4,2; O="-DFW_SCHED_ONLY -DFW_ONEPASS"
b base_ideal $C RVBASE=0x20060000 $W DEFS="$O";                for p in am aa; do job base_ideal $p base_ideal_$p 0x20060000; done
b base_same  $C $W DEFS="$O";                                  for p in am aa; do job base_same $p base_same_$p 0x20020000 --banks; done
for q in 25 50 100 200; do b base_q$q $C RVBASE=0x20060000 QUANTUM=${q}000 $W DEFS="$O"; job base_q$q am base_q${q}_am 0x20060000 --banks; done
job base_q100 aa base_q100_aa 0x20060000 --banks; job base_q100 rr base_q100_rr 0x20060000 --banks

# 3. Random workloads. Each task in use takes 0.3-2 M cycles on its faster core.
#    Fixed seed; every workload drawn is run and reported. Two Hazard3 cores are
#    simulated unless even their ideal time is over 1.5x that of two M33 cores.
python3 - > ../build/mixes.txt <<'P'
import random
r = random.Random(2350); A = [22.0e3, 181e3, 67.7e3, 76.0e3, 260e3, 379e3]; V = [25.1e3, 186e3, 1934e3, 102e3, 263e3, 2558e3]   # cycles per repetition, ordinary functions
best = lambda t: max(sum(t) / 2, max(t))
def show(name, use):
    n = [max(1, round(r.uniform(.3e6, 2e6) / min(A[k], V[k]))) if k in use else 0 for k in range(6)]
    a, v = ([m * t for m, t in zip(n, T)] for T in (A, V)); print(name, ','.join(map(str, n)), 'rr' if best(v) < 1.5 * best(a) else '')
for i in range(10): show(f'mix{i}', range(6))
for i in range(10): show(f'three{i}', r.sample(range(6), 3))     # any three of the six tasks
for i in range(4): show(f'int{i}', (0, 1, 3, 4))                  # integer tasks only
for i in range(2): show(f'float{i}', (2, 5))                      # floating-point tasks only
P
while read -r n reps rr; do b $n $C RVBASE=0x20060000 REPS=$reps DEFS="$O"; for p in am aa $rr; do job $n $p ${n}_$p 0x20060000 --banks; done; done < ../build/mixes.txt
xargs -P ${JOBS:-2} -I{} sh -c '{}' < "$jobs"; cp ../build/mixes.txt "$R/mixes.txt"; rm "$jobs"

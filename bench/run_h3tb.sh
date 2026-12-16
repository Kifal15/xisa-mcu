#!/usr/bin/env bash
# Run every Embench image of a target (h3tb or h3tb_imac) on the Hazard3 RTL
# testbench; print "bench cycles ok".  usage: run_h3tb.sh [h3tb|h3tb_imac]
set -u
TB="${H3TB:?set H3TB to the Verilator testbench binary (tb-rp2350)}"
cd "$(dirname "$0")"
T="${1:-h3tb}"
mkdir -p out/logs
for b in out/$T/*.bin; do
  n=$(basename "$b" .bin)
  echo "$n"
done | xargs -P 2 -I{} sh -c '"$0" --bin out/$1/{}.bin --cycles 100000000 > out/logs/$1_{}.log 2>&1; true' "$TB" "$T"
for f in out/logs/${T}_*.log; do
  n=$(basename "$f" .log); n=${n#${T}_}
  line=$(grep "^XB cycles" "$f" | tail -1)
  cyc=$(echo "$line" | sed -E 's/.*cycles=0x([0-9a-f]+).*/\1/'); ok=$(echo "$line" | sed -E 's/.*ok=([01]).*/\1/')
  [ -n "$line" ] && printf "%s %d %s\n" "$n" $((16#$cyc)) "$ok" || echo "$n FAIL 0"
done

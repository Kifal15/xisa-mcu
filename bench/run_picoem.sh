#!/usr/bin/env bash
# Run every image of a picoem target; print "bench cycles ok".
#   usage: run_picoem.sh <picoem_arm|picoem_rv_imac>
set -u
RUN="${PICOEM_RUN:?set PICOEM_RUN to the m33run binary}"
T="$1"; A=arm; [ "$T" != picoem_arm ] && A=rv
cd "$(dirname "$0")"
for b in out/$T/*.bin; do
  n=$(basename "$b" .bin)
  r=$(timeout 600 "$RUN" "$A" "$b" 3000000000 2>/dev/null | tail -1)
  case "$r" in TIMEOUT*|"") echo "$n FAIL 0";; *) echo "$n $r";; esac
done

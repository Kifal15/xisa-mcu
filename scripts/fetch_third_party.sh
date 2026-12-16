#!/usr/bin/env bash
# Fetch benchmark sources (not redistributed in this repo).
#   Embench-IoT 1.0 (GPL-3.0) and CoreMark (EEMBC, Apache-2.0 style licence).
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p third_party
if [ ! -d third_party/embench-iot ]; then
  git clone -q https://github.com/embench/embench-iot.git third_party/embench-iot
  git -C third_party/embench-iot checkout -q embench-1.0
fi
if [ ! -f third_party/coremark/core_main.c ]; then
  git clone -q --depth 1 https://github.com/eembc/coremark.git third_party/coremark-src
  mkdir -p third_party/coremark
  cp third_party/coremark-src/{core_list_join.c,core_main.c,core_matrix.c,core_state.c,core_util.c,coremark.h,LICENSE.md} third_party/coremark/
fi
echo "third_party ready"

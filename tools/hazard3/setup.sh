#!/usr/bin/env bash
# Build the Hazard3 Verilator testbench in the RP2350 configuration.
# Needs: git, verilator (5.x), clang++. Output: tools/hazard3/tb-rp2350
set -euo pipefail
cd "$(dirname "$0")"
REV=8af992930f71a69b0e06c38734c1094f41a05ca0
[ -d Hazard3 ] || git clone -q https://github.com/Wren6991/Hazard3.git
cd Hazard3 && git checkout -q $REV && git submodule update --init --depth 1 scripts
cp ../config_rp2350.vh test/sim/tb_common/hdl/
cd test/sim/tb_verilator
make CONFIG=rp2350 build-tb/vcc.touch
VR=$(verilator --getenv VERILATOR_ROOT)
make -C build-tb/obj_dir -f Vtb.mk VERILATOR_ROOT="$VR" CXX=clang++ OPT_FAST=-O2 OPT_SLOW=-O1 -j"$(nproc)"
touch build-tb/vlib.touch
make CONFIG=rp2350 CXX=clang++
cp tb-rp2350 ../../../../tb-rp2350

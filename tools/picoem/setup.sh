#!/usr/bin/env bash
# Fetch rp2350-emu 0.2.6 from crates.io, apply five patches and build the benchmark runner.
#   picoem_dp_transfers.patch  64-bit FP register transfers
#   picoem_cosim_hooks.patch   per-core fetch state, access log and stall hook for cosim/
#   picoem_vsel.patch          VSEL / VMAXNM / VMINNM operand decoding
#   picoem_m33_timing.patch    instruction timing after the RP2350 datasheet, section 3.7.4.9
#                              (XB_M33_TIMING=crate selects the crate's own timing table)
#   picoem_fault_injection.patch  flip a bit in a load; PICOEM_OLD_VSEL=1 brings the VSEL error back
#                              (both only used by cosim/inject.hpp)
# Output: tools/picoem/target/release/m33run. check/ compares the timing with silicon.
set -euo pipefail
cd "$(dirname "$0")"
if [ ! -d rp2350-emu-patched ]; then
  tmp=$(mktemp -d)
  curl -sSL https://crates.io/api/v1/crates/rp2350-emu/0.2.6/download -o "$tmp/c.tar.gz"
  tar xzf "$tmp/c.tar.gz" -C "$tmp"
  mv "$tmp/rp2350-emu-0.2.6" rp2350-emu-patched
  (cd rp2350-emu-patched && patch -p1 < ../picoem_dp_transfers.patch && patch -p1 < ../picoem_cosim_hooks.patch && patch -p1 < ../picoem_vsel.patch && patch -p1 < ../picoem_m33_timing.patch && patch -p1 < ../picoem_fault_injection.patch)
fi
cargo build --release

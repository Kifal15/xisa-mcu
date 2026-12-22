#!/usr/bin/env bash
# Fetch rp2350-emu 0.2.6 from crates.io, apply two patches (64-bit FP transfers;
# per-core fetch state, access log and stall hook for cosim/), and build the m33run
# benchmark runner. Output: tools/picoem/target/release/m33run
set -euo pipefail
cd "$(dirname "$0")"
if [ ! -d rp2350-emu-patched ]; then
  tmp=$(mktemp -d)
  curl -sSL https://crates.io/api/v1/crates/rp2350-emu/0.2.6/download -o "$tmp/c.tar.gz"
  tar xzf "$tmp/c.tar.gz" -C "$tmp"
  mv "$tmp/rp2350-emu-0.2.6" rp2350-emu-patched
  (cd rp2350-emu-patched && patch -p1 < ../picoem_dp_transfers.patch && patch -p1 < ../picoem_cosim_hooks.patch)
fi
cargo build --release

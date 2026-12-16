#!/usr/bin/env bash
# Build both images and run the mixed-ISA simulation headless.
set -euo pipefail
cd "$(dirname "$0")/.."
RENODE="${RENODE:-renode}"
make -s
rm -f build/*.log
"$RENODE" --disable-xwt --console --plain -e "include @sim/run.resc; emulation RunFor \"${SIM_SECONDS:-3}\"; quit" > build/renode.out 2>&1 || true
echo "=== Arm Cortex-M33 (uart0) ==="; cat build/uart0_arm.log 2>/dev/null || echo "(no output)"
echo "=== RISC-V Hazard3-class (uart1) ==="; cat build/uart1_riscv.log 2>/dev/null || echo "(no output)"

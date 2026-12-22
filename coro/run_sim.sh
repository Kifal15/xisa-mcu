#!/usr/bin/env bash
# Run the coroutine-migration test on the mixed Arm+RISC-V Renode platform.
set -euo pipefail
cd "$(dirname "$0")/.."; rm -f build/coro/uart.log
"${RENODE:-renode}" --disable-xwt --console --plain -e "include @coro/run.resc; emulation RunFor \"${SIM_SECONDS:-8}\"; quit" > build/coro/renode.out 2>&1 || true
cat build/coro/uart.log

#!/usr/bin/env bash
# Link the co-simulator. HAZARD3_OBJ: Verilator obj_dir built by tools/hazard3/setup.sh
set -euo pipefail
cd "$(dirname "$0")"; O=${HAZARD3_OBJ:-../tools/hazard3/Hazard3/test/sim/tb_verilator/build-tb/obj_dir}
(cd arm_model && cargo build --release -q 2>/dev/null)
clang++ -O3 -std=c++17 -I"$O" -I"$(verilator --getenv VERILATOR_ROOT)/include" cosim.cpp "$O"/*.o arm_model/target/release/libxcosim_arm.a -lpthread -ldl -lm -latomic -o "${XCOSIM:-xcosim}"

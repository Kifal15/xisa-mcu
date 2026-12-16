# Firmware for the mixed-ISA (Arm + RISC-V) RP2350-like system.
# Same GCC major version for both ISAs; -ffp-contract=off keeps float
# results bit-identical across ISAs (no FMA contraction on the Arm side).
ARMCC  = arm-none-eabi-gcc
RVCC   = riscv64-unknown-elf-gcc
CFLAGS = -O2 -g -ffreestanding -nostdlib -nostartfiles -ffp-contract=off -Wall -Wextra -Wl,--gc-sections
ARMF   = -mcpu=cortex-m33 -mthumb -mfloat-abi=hard -mfpu=fpv5-sp-d16
RVF    = -march=$(RVARCH) -mabi=ilp32
# Renode 1.15.3 mis-emulates the Zbb rol/ror instructions (verified against the
# Hazard3 RTL and a host reference), so the Renode build uses plain RV32IMAC.
# Cycle measurements on the Hazard3 RTL use the full RP2350 ISA (bench/).
RVARCH ?= rv32imac_zicsr_zifencei
SHARED = shared/xrt.c

all: build/arm.elf build/riscv.elf

build/arm.elf: arm/start.c arm/main.c $(SHARED) shared/xisa.h shared/xrt.h arm/link.ld
	@mkdir -p build
	$(ARMCC) $(ARMF) $(CFLAGS) -T arm/link.ld arm/start.c arm/main.c $(SHARED) -o $@ -lgcc

build/riscv.elf: riscv/start.S riscv/main.c $(SHARED) shared/xisa.h shared/xrt.h riscv/link.ld
	@mkdir -p build
	$(RVCC) $(RVF) $(CFLAGS) -T riscv/link.ld riscv/start.S riscv/main.c $(SHARED) -o $@ -lgcc

clean:
	rm -rf build
.PHONY: all clean

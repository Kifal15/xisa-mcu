CC      = clang
CFLAGS  = -Os -g -ffreestanding -nostdlib -fno-builtin -Wall -Wextra
ARMF    = --target=thumbv8m.main-none-eabi -mcpu=cortex-m33 -mthumb -mfloat-abi=soft
RVF     = --target=riscv32-unknown-elf -march=rv32imac_zba_zbb_zbs -mabi=ilp32
LDF     = -fuse-ld=lld -Wl,--gc-sections -static

all: build/arm.elf build/riscv.elf

build/arm.elf: arm/start.c arm/main.c shared/xisa.h arm/link.ld
	@mkdir -p build
	$(CC) $(ARMF) $(CFLAGS) $(LDF) -T arm/link.ld arm/start.c arm/main.c -o $@

build/riscv.elf: riscv/start.S riscv/main.c shared/xisa.h riscv/link.ld
	@mkdir -p build
	$(CC) $(RVF) $(CFLAGS) $(LDF) -T riscv/link.ld riscv/start.S riscv/main.c -o $@

clean:
	rm -rf build
.PHONY: all clean

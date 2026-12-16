//! Run one bare-metal benchmark image on the picoem RP2350 emulator.
//! usage: m33run <arm|rv> <image.bin> [max_cycles]
//! Loads the flat image at 0x2000_0000 (SRAM), starts core 0 at that
//! address, holds core 1, and runs until the firmware marks its result
//! record done. Prints "cycles ok" from the firmware-measured counter.
use rp2350_emu::{Arch, Config, EmulatorBuilder};

const BASE: u32 = 0x2000_0000;
const RESULT: u32 = 0x2000_0000 + 0x80000 - 0x80; // matches bench/ld/picoem.ld
const MAGIC: u32 = 0x5842_4e43;

fn main() {
    let a: Vec<String> = std::env::args().collect();
    let is_rv = a[1] == "rv";
    let arch = if is_rv { Arch::RiscV } else { Arch::Arm };
    let img = std::fs::read(&a[2]).expect("image");
    let max: u64 = a.get(3).map(|s| s.parse().unwrap()).unwrap_or(2_000_000_000);
    let mut emu = EmulatorBuilder::new(Config::default()).arch(arch).build().unwrap();
    emu.load_image(BASE, &img);
    emu.poke(RESULT, 0);
    emu.poke(RESULT + 4, 0);
    match is_rv {
        false => {
            emu.core_mut(1).halt();
            let c = emu.core_mut(0);
            c.regs.set_pc(BASE);
            c.regs.xpsr |= 1 << 24;
            c.regs.set_sp(BASE + 0x80000 - 0x100);
            c.wake();
        }
        true => {
            emu.core_riscv_mut(1).set_halted(true);
            let c = emu.core_riscv_mut(0);
            c.set_pc(BASE);
            c.set_halted(false);
        }
    }
    let chunk: u64 = std::env::var("XB_CHUNK").ok().map(|s| s.parse().unwrap()).unwrap_or(1_000_000);
    let mut ran = 0u64;
    while ran < max {
        emu.run(chunk).unwrap();
        ran += chunk;
        if std::env::var("XB_DEBUG").is_ok() { eprintln!("ran={} cyc0={}", ran, emu.core_cycles(0)); }
        if emu.peek(RESULT + 4) == 1 && emu.peek(RESULT) == MAGIC {
            let n = emu.peek(RESULT + 16).min(11);
            let extra: Vec<String> = (0..n).map(|i| emu.peek(RESULT + 20 + 4 * i).to_string()).collect();
            println!("{} {}{}{}", emu.peek(RESULT + 8), emu.peek(RESULT + 12), if n > 0 { " " } else { "" }, extra.join(" "));
            return;
        }
    }
    if is_rv { println!("TIMEOUT rv pc={:#x} mcause={:#x} cyc={}", emu.core_riscv(0).pc(), emu.core_riscv(0).mcause(), emu.core_cycles(0)); } else { println!("TIMEOUT arm pc={:#x} cyc={}", emu.core(0).regs.pc(), emu.core_cycles(0)); }
    std::process::exit(2);
}

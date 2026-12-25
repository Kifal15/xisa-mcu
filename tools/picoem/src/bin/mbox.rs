//! Run a 256 kB+ SRAM image that uses the oracle's mailbox at 0x2004_0000; print the CYCLES word.
use rp2350_emu::{Config, EmulatorBuilder};
fn main() {
    let img = std::fs::read(std::env::args().nth(1).unwrap()).unwrap();
    let mut emu = EmulatorBuilder::new(Config::default()).step_quantum(1).build().unwrap();
    emu.load_image(0x2000_0000, &img);
    emu.core_mut(1).halt();
    { let c = emu.core_mut(0); c.regs.set_pc(0x2000_0000); c.regs.xpsr |= 1 << 24; c.regs.set_sp(0x2007_ff00); c.wake(); }
    emu.poke(0xE000_EDFC, 1 << 24); emu.poke(0xE000_1000, 1);
    for _ in 0..200_000 { emu.step().unwrap(); if emu.peek(0x2004_0004) == 1 { println!("{}", emu.peek(0x2004_0010)); return; } }
    println!("-1");
}

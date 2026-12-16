use rp2350_emu::{Config, EmulatorBuilder};
fn main() {
    let a: Vec<String> = std::env::args().collect();
    let img = std::fs::read(&a[1]).unwrap();
    let mut emu = EmulatorBuilder::new(Config::default()).step_quantum(1).build().unwrap();
    emu.load_image(0x2000_0000, &img);
    emu.core_mut(1).halt();
    { let c = emu.core_mut(0); c.regs.set_pc(0x2000_0000); c.regs.xpsr |= 1<<24; c.regs.set_sp(0x2007ff00); c.wake(); }
    let mut hist = std::collections::VecDeque::new();
    for _ in 0..200_000_000u64 {
        let pc = emu.core(0).regs.pc();
        if pc < 0x2000_0000 { println!("left RAM; last pcs: {:x?}", hist); return; }
        hist.push_back(pc); if hist.len() > 4 { hist.pop_front(); }
        emu.step().unwrap();
    }
    println!("no fault");
}

//! Cortex-M33 side of the co-simulator. The picoem memory array is the single
//! copy of SRAM; the Hazard3 testbench reads and writes it through this API.
use rp2350_emu::{Config, Emulator, EmulatorBuilder};

pub struct Xm { emu: Emulator, before: [u64; 2], pc: [u32; 2], last: [u32; 2] }

#[no_mangle]
pub extern "C" fn xm_new() -> *mut Xm {
    let mut emu = EmulatorBuilder::new(Config::default()).step_quantum(1).build().unwrap();
    emu.core_mut(0).halt(); emu.core_mut(1).halt();
    Box::into_raw(Box::new(Xm { emu, before: [0; 2], pc: [0; 2], last: [0; 2] }))
}
/// # Safety
/// `x` comes from xm_new; `img` points to `len` readable bytes.
#[no_mangle]
pub unsafe extern "C" fn xm_load(x: *mut Xm, addr: u32, img: *const u8, len: usize) { (*x).emu.load_image(addr, std::slice::from_raw_parts(img, len)); }
/// Start Arm core `id` at `entry`. The firmware sets its own stack pointer.
#[no_mangle]
pub unsafe extern "C" fn xm_start(x: *mut Xm, id: u32, entry: u32) {
    let c = (*x).emu.core_mut(id as usize);
    c.regs.set_pc(entry); c.regs.xpsr |= 1 << 24; c.regs.set_sp(0x2000_1000); c.wake();
}
/// Advance both Arm cores by one cycle.
#[no_mangle]
pub unsafe extern "C" fn xm_cycle(x: *mut Xm) {
    let x = &mut *x;
    for i in 0..2 { let c = x.emu.core_mut(i); x.before[i] = c.cycles(); x.pc[i] = c.regs.pc(); c.counters.xlog_n = 0; }
    x.emu.step_cores();
}
/// If core `id` began an instruction in this cycle, writes the SRAM addresses it
/// touches (instruction fetch first) to `out` and returns how many; `cost`
/// receives the length of the instruction in cycles.
#[no_mangle]
pub unsafe extern "C" fn xm_access(x: *mut Xm, id: u32, out: *mut u32, cost: *mut u32) -> u32 {
    let x = &mut *x; let i = id as usize; let c = x.emu.core(i);
    let d = c.cycles() - x.before[i]; *cost = d as u32;
    if d == 0 { return 0; }
    let (pc, mut n) = (x.pc[i], 0);
    if pc >> 2 != x.last[i] >> 2 && pc >> 28 == 2 { *out = pc; n = 1; }      // one 32-bit fetch per word
    x.last[i] = pc;
    for k in 0..c.counters.xlog_n { *out.add(n) = c.counters.xlog[k]; n += 1; }
    n as u32
}
#[no_mangle] pub unsafe extern "C" fn xm_stall(x: *mut Xm, id: u32, n: u32) { (*x).emu.core_mut(id as usize).add_stall(n as u64) }
#[no_mangle] pub unsafe extern "C" fn xm_read32(x: *mut Xm, a: u32) -> u32 { (*x).emu.bus.memory.peek32(a & !3) }
#[no_mangle] pub unsafe extern "C" fn xm_write8(x: *mut Xm, a: u32, v: u8) { (*x).emu.bus.memory.poke8(a, v) }
#[no_mangle] pub unsafe extern "C" fn xm_write32(x: *mut Xm, a: u32, v: u32) { (*x).emu.bus.memory.poke32(a, v) }
#[no_mangle] pub unsafe extern "C" fn xm_pc(x: *mut Xm, id: u32) -> u32 { (*x).emu.core(id as usize).regs.pc() }

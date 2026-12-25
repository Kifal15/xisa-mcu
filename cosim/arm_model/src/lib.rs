//! Cortex-M33 side of the co-simulator. The picoem memory array is the single
//! copy of SRAM; the Hazard3 testbench reads and writes it through this API.
use rp2350_emu::{Config, Emulator, EmulatorBuilder};

pub struct Xm { emu: Emulator, before: [u64; 2] }

#[no_mangle]
pub extern "C" fn xm_new() -> *mut Xm {
    let mut emu = EmulatorBuilder::new(Config::default()).step_quantum(1).build().unwrap();
    emu.core_mut(0).halt(); emu.core_mut(1).halt();
    Box::into_raw(Box::new(Xm { emu, before: [0; 2] }))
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
    for i in 0..2 { let c = x.emu.core_mut(i); x.before[i] = c.cycles(); c.counters.xlog_n = 0; c.counters.flog_n = 0; }
    x.emu.step_cores();
}
/// SRAM accesses begun by core `id` in this cycle. The code port's 32-bit fetches
/// go to `fetch`, the data port's accesses to `data`; `cost` receives the number
/// of cycles the instructions take. Returns fetches | data << 8.
#[no_mangle]
pub unsafe extern "C" fn xm_access(x: *mut Xm, id: u32, fetch: *mut u32, data: *mut u32, cost: *mut u32) -> u32 {
    let x = &mut *x; let i = id as usize; let c = x.emu.core(i);
    let d = c.cycles() - x.before[i]; *cost = d as u32;
    if d == 0 { return 0; }
    for k in 0..c.counters.flog_n { *fetch.add(k) = c.counters.flog[k]; }
    for k in 0..c.counters.xlog_n { *data.add(k) = c.counters.xlog[k]; }
    c.counters.flog_n as u32 | (c.counters.xlog_n as u32) << 8
}
#[no_mangle] pub unsafe extern "C" fn xm_stall(x: *mut Xm, id: u32, n: u32) { (*x).emu.core_mut(id as usize).add_stall(n as u64) }
#[no_mangle] pub unsafe extern "C" fn xm_read32(x: *mut Xm, a: u32) -> u32 { (*x).emu.bus.memory.peek32(a & !3) }
#[no_mangle] pub unsafe extern "C" fn xm_write8(x: *mut Xm, a: u32, v: u8) { (*x).emu.bus.memory.poke8(a, v) }
#[no_mangle] pub unsafe extern "C" fn xm_write32(x: *mut Xm, a: u32, v: u32) { (*x).emu.bus.memory.poke32(a, v) }
#[no_mangle] pub unsafe extern "C" fn xm_pc(x: *mut Xm, id: u32) -> u32 { (*x).emu.core(id as usize).regs.pc() }
// ---- Fault injection (cosim/inject.hpp; tools/picoem/picoem_fault_injection.patch) ----
/// Flip bit `bit` of integer register `r` (0-12, 13 = SP, 14 = LR).
#[no_mangle] pub unsafe extern "C" fn xm_flip_reg(x: *mut Xm, id: u32, r: u32, bit: u32) {
    let g = &mut (*x).emu.core_mut(id as usize).regs;
    if r == 13 { let v = g.sp() ^ (1 << bit); g.set_sp(v) } else { g.r[r as usize] ^= 1 << bit }
}
/// Flip bit `bit` (modulo the access size) of the next value core `id` loads from SRAM.
#[no_mangle] pub unsafe extern "C" fn xm_flip_load(x: *mut Xm, id: u32, bit: u32) { (*x).emu.core_mut(id as usize).counters.flip_load = 1 + bit }
/// Address of the load that was hit, 0 while the flip is still pending.
#[no_mangle] pub unsafe extern "C" fn xm_flip_hit(x: *mut Xm, id: u32) -> u32 { (*x).emu.core(id as usize).counters.flip_hit.0 }
#[no_mangle] pub unsafe extern "C" fn xm_halt(x: *mut Xm, id: u32) { (*x).emu.core_mut(id as usize).halt() }
#[no_mangle] pub unsafe extern "C" fn xm_set_pc(x: *mut Xm, id: u32, pc: u32) { (*x).emu.core_mut(id as usize).regs.set_pc(pc) }

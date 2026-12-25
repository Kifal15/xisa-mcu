// Boot a UF2 file of the kit in an emulated RP2350 with the RP2350 boot ROM and both
// kinds of core, and print what the program sends over USB and UART0.
//
//   node emu.js FILE.uf2 [--unwired] [--stuck-archsel] [--seconds N] [--uart] [--out LOG]
//
// Emulator: rp2350js (https://github.com/c1570/rp2350js), which runs either two Arm or two
// RISC-V cores. This file adds what mixed mode needs, following the RP2350 datasheet:
//   - ARCHSEL is sampled when a core leaves reset, ARCHSEL_STATUS follows (section 3.9)
//   - PSM FRCE_OFF.PROC1 holds core 1 in reset
//   - a watchdog reset starts a new chip that keeps SRAM, flash, ARCHSEL and the watchdog's
//     scratch and reason registers (rp2350js itself would reset only the cores)
// --unwired:       SEV on an Arm core does not wake a Hazard3 core in h3.block. The
//                  datasheet does not say whether it does.
// --stuck-archsel: ARCHSEL ignores writes, like a chip whose OTP flags forbid the switch.
// --salt-lost:     an Arm core 1 loses its RCP salt in every reset. By default only when it was a
//                  RISC-V core in between; the SDK's multicore_reset_core1() relies on that.
// --hang N:        core 1 stops N cycles after its first start, to test the watchdog path.
// --sram-lost:     SRAM does not survive the watchdog reset.
// --key C:         send this key when the first log has arrived, then wait for the next one.
'use strict';
const path = require('path'), fs = require('fs'), R = path.resolve(process.env.RP2350JS || path.join(__dirname, '../../build/deps/rp2350js'), 'dist/cjs');
const { RP2350, USBCDC } = require(R + '/index.js'), { CPU } = require(R + '/riscv/cpu.js');
const arg = (n, d) => { const i = process.argv.indexOf(n); return i < 0 ? d : process.argv[i + 1]; }, has = (n) => process.argv.includes(n);
const log = (s) => process.stderr.write('[emu] ' + s + '\n'), dec = new TextDecoder(), PROC1 = 1 << 24, ARCHSEL = 0x158, STATUS = 0x15c;
let chip, archsel = 0, resets = 0, seconds = 0, hang = +arg('--hang', 0), usb = '', uart = '', reboot = false;

function power(old) {
  chip = new RP2350({ coreArch: 'arm' }); const me = chip;
  me.logger = { debug() {}, info() {}, warn(c, m) { if (has('-v')) log(c + ' ' + m); }, error(c, m) { log(c + ' ' + m); } };
  const arm = [me.core[0], me.core[1]], rv = [new CPU(me, 'RV0', 0), new CPU(me, 'RV1', 1)], psm = me.psm, otp = me.otp; let held = false, status = 0, frceOff = 0, started = 0;
  const plug = (k) => {                                        // core k leaves reset
    const riscv = (archsel >> k) & 1, now = Math.max(arm[0].cycles, rv[0].cycles, arm[1].cycles, rv[1].cycles);
    const st = me.ppb.coreState[k], keep = me.booted && !riscv && !((status >> k) & 1) && !has('--salt-lost') && [st.rcpSalt, st.rcpSaltValid];
    status = (status & ~(1 << k)) | (riscv << k); me.core[k] = riscv ? rv[k] : arm[k]; me.core[k].reset(); me.core[k].cycles = now;
    if (keep) [st.rcpSalt, st.rcpSaltValid] = keep;
    me.core[0].setOtherCore(me.core[1]); me.core[1].setOtherCore(me.core[0]); started = now;
  };
  const otpRead = otp.readUint32.bind(otp), otpWrite = otp.writeUint32.bind(otp), psmRead = psm.readUint32.bind(psm), psmWrite = psm.writeUint32.bind(psm);
  otp.readUint32 = (o) => o === ARCHSEL ? archsel : o === STATUS ? status : otpRead(o);
  otp.writeUint32 = (o, v) => { if (o === ARCHSEL) { if (!has('--stuck-archsel')) archsel = v & 3; } else if (o !== STATUS) otpWrite(o, v); };
  psm.readUint32 = (o) => o === 4 ? frceOff : psmRead(o);
  psm.writeUint32 = (o, v) => { if (o !== 4) return psmWrite(o, v); frceOff = v; const h = !!(v & PROC1); if (held && !h) { plug(1); resets++; } held = h; };
  psm.writeUint32Atomic = (o, v, t) => { const c = psm.readUint32(o); psm.writeUint32(o, (t === 1 ? c ^ v : t === 2 ? c | v : c & ~v) >>> 0); };
  me.stepCores = function () {
    const c0 = this.core[0], c1 = this.core[1]; this.currentCore = 0; const before = c0.cycles; c0.executeInstruction(); this.currentCore = 1;
    if (held || (hang && c1 === rv[1] && resets && c0.cycles - started > hang)) c1.cycles = c0.cycles; else c1.executeInstructionsUpTo(c0.cycles);
    return c0.cycles - before;
  };
  me.reset = function () { plug(0); plug(1); me.booted = true; };
  // DWT cycle counter of the Cortex-M33, which rp2350js does not have
  const ppb = me.ppb, ppbRead = ppb.readUint32ViaCore.bind(ppb), ppbWrite = ppb.writeUint32ViaCore.bind(ppb), base = [0, 0], ctrl = [0, 0];
  ppb.readUint32ViaCore = (o, c) => o === 0x1004 ? (arm[c].cycles - base[c]) >>> 0 : o === 0x1000 ? ctrl[c] : ppbRead(o, c);
  ppb.writeUint32ViaCore = (o, v, c) => { if (o === 0x1004) base[c] = arm[c].cycles - v; else if (o === 0x1000) ctrl[c] = v; else ppbWrite(o, v, c); };
  // Global exclusive monitor between the two kinds of core (datasheet 2.1.6): rp2350js has it only for LR/SC, so the
  // atomics line of the smoke test shows that the firmware is right, not that the chip's monitor behaves like this.
  for (const c of arm) c.invalidateLrReservation = () => { c.exclusiveOpen = false; };
  if (has('--unwired')) for (const c of arm) { const f = c.fireSEV.bind(c); c.fireSEV = () => { if (!(c.otherCore instanceof CPU)) f(); }; }
  me.watchdog.onWatchdogTrigger = () => { reboot = true; };
  me.uart[0].onByte = (b) => { uart += String.fromCharCode(b); if (has('--uart')) process.stdout.write(String.fromCharCode(b)); };
  me.cdc = new USBCDC(me.usbCtrl); me.cdc.onDeviceConnected = () => log('USB serial port connected');
  me.cdc.onSerialData = (v, n) => { const s = dec.decode(v.subarray(0, n)); usb += s; if (!has('--uart')) process.stdout.write(s); };
  if (old) { if (!has('--sram-lost')) me.sram.set(old.sram); me.flash.set(old.flash); me.watchdog.scratchData.set(old.watchdog.scratchData); me.watchdog.reason = old.watchdog.reason; } else me.loadFirmware(process.argv[2], { initChip: false });
  me.reset();
}
power();
const limit = +arg('--seconds', 60), t0 = Date.now(); let key = arg('--key'), from = 0, done = false, fault = '';
while (!done && seconds + chip.clock.nanos / 1e9 < limit) {
  try { for (let i = 0; i < 20000 && !reboot; i++) chip.step(); }
  catch (e) { fault = e.message; log('exception: ' + fault); break; }
  if (reboot) { reboot = false; seconds += chip.clock.nanos / 1e9; if (resets) hang = 0; log(`chip reset by the watchdog after ${seconds.toFixed(2)} s, ARCHSEL ${archsel}`); power(chip); }
  if (usb.indexOf('#HW keys', from) >= 0) { if (key) { from = usb.length; chip.cdc.sendSerialByte(key.charCodeAt(0)); log('sent key ' + key); key = undefined; } else done = true; }
}
if (arg('--out')) fs.writeFileSync(arg('--out'), usb.replace(/\r/g, ''));
log(`${done ? 'finished' : 'NOT FINISHED'} after ${(seconds + chip.clock.nanos / 1e9).toFixed(2)} s of chip time (${((Date.now() - t0) / 1000).toFixed(0)} s), core 1 released ${resets} times, clk_sys ${chip.clkSys / 1e6} MHz, pcs ${chip.core.map((c) => c.PC.toString(16)).join(' ')}`);
if (!done && !has('--uart')) process.stdout.write('--- UART0 ---\n' + uart);
process.exit(done && !/FAILED|MISMATCH/.test(usb.slice(from)) ? 0 : 1);

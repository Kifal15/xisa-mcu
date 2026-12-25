#!/usr/bin/env python3
"""Run the hardware kit on a Pico 2, save the logs, compare them with the simulation.

  python capture.py                 all four kits: copies each UF2 to the board, reads the
                                    log over USB, restarts the board for the next one
  python capture.py 1 2             only these kits (1 smoke, 2 mixed, 3 Arm+Arm, 4 RISC-V+RISC-V)
  python capture.py --port COM5     read the kit that is already on the board
  python capture.py --log FILE      import a log saved with a terminal program
  python capture.py --compare       only compare the logs saved earlier

Needs Python 3.8+ and pyserial (python -m pip install pyserial). Works on Windows, Linux
and macOS. Logs go to results/raw/hw/, one file per run, with the names and the format of
results/raw/cosim/, so analysis/cosim_table.py results/raw/hw prints the full table.
"""
import argparse, glob, os, re, shutil, statistics as st, string, sys, time
HERE = os.path.dirname(os.path.abspath(__file__)); RAW = os.path.join(HERE, '..', 'results', 'raw')
KITS = {1: '1_smoke', 2: '2_mixed', 3: '3_arm_arm', 4: '4_riscv_riscv'}
VID, PIDS = 0x2E8A, (0x0009,)

# ---- board --------------------------------------------------------------------
def drive():
    if os.name == 'nt': c = [f'{x}:\\' for x in string.ascii_uppercase if x not in 'ABC']
    else: c = glob.glob('/media/*/*') + glob.glob('/run/media/*/*') + glob.glob('/Volumes/*')
    for d in c:
        try:
            if 'RP2350' in open(os.path.join(d, 'INFO_UF2.TXT')).read(): return d
        except OSError: pass
def port():
    from serial.tools import list_ports
    for p in list_ports.comports():
        if p.vid == VID and p.pid in PIDS: return p.device
def wait(what, f, seconds):
    t = time.time(); told = False
    while time.time() - t < seconds:
        r = f()
        if r: return r
        if not told and time.time() - t > 3: print(f'  waiting for {what} ...', flush=True); told = True
        time.sleep(.3)
    sys.exit(f'No {what} after {seconds} s. See "If something goes wrong" in hw/README.md.')
def flash(kit):
    print(f'{kit}: copying to the board')
    d = wait('the board as a USB drive (hold BOOTSEL while plugging it in)', drive, 180)
    src = os.path.join(HERE, 'prebuilt', kit + '.uf2')
    try:
        shutil.copyfile(src, os.path.join(d, kit + '.uf2'))
        if hasattr(os, 'sync'): os.sync()
    except OSError as e:                    # the board restarts as soon as it has the last block, sometimes before the copy returns
        if drive(): raise SystemExit(f'copy failed: {e}')
    time.sleep(2)
def read(dev, restart):
    import serial
    for _ in range(20):                     # the port can be busy for a moment after it appears
        try: s = serial.Serial(dev, 115200, timeout=1); break
        except (OSError, serial.SerialException): time.sleep(.5)
    else: sys.exit(f'cannot open {dev}: is another terminal program using it?')
    buf, t, asked = b'', time.time(), False
    while b'#HW keys' not in buf:
        try: buf += s.read(4096)
        except (OSError, serial.SerialException): print('  the port closed early; saving what arrived'); break
        if not buf and time.time() - t > 5 and not asked: s.write(b'p'); asked = True
        if time.time() - t > 60: print('  the log stopped early; saving what arrived'); break
    if restart:
        try: s.write(b'b'); s.flush(); time.sleep(.5)
        except (OSError, serial.SerialException): pass
    s.close(); return buf.decode('ascii', 'replace').replace('\r', '')

# ---- logs ---------------------------------------------------------------------
def save(text, out):
    m = re.search(r'#HW xisa-hw \d+ kit (\S+)', text)
    if not m: sys.exit('this is not a log of the kit (no "#HW xisa-hw" line)')
    text = text[m.start():].split('#HW keys')[0]; os.makedirs(out, exist_ok=True)
    open(os.path.join(out, m[1] + '_full.txt'), 'w', newline='\n').write(text); bad = []
    for name, body, end in re.findall(r'^#HW begin (\S+)\n(.*?)^(#HW end \1 .*?)$', text, re.M | re.S):
        open(os.path.join(out, name + '.txt'), 'w', newline='\n').write(body + end + '\n')
        if ' ok' not in end: bad.append(name)
    done = re.search(r'^#HW done runs (\d+) failed (\d+)', text, re.M)
    print(f'{m[1]}: ' + (f'{done[1]} runs, {done[2]} failed' if done else 'INCOMPLETE LOG') + (': ' + ' '.join(bad) if bad else ''))
    for l in re.findall(r'^#HW (?:error|fault).*$', text, re.M): print('  ' + l)
    if 'timed-start-tries' in text: print('  note: core 1 did not answer the normal start sequence and was started by the timed method (hw/host/core1.c). Worth reporting.')

def load(d):
    r = {}
    for f in glob.glob(os.path.join(d, '*.txt')):
        t, n = open(f).read(), os.path.basename(f)[:-4]
        if n.endswith('_full') or not re.search('ALL OK|PAIR OK|SMOKE OK|MICRO OK', t) or 'MISMATCH' in t: continue
        v = {'task': {k: (int(a), int(b)) for k, a, b in re.findall(r'^task (\S+) +arm (\d+) rv (\d+)', t, re.M)}, 'pair': {k: int(a) for k, a in re.findall(r'^pair-task (\S+) +(\d+)', t, re.M)},
             'lat': {k: tuple(map(int, x)) for k, *x in re.findall(r'^latency (\S+) n (\d+) avg (\d+) min (\d+) max (\d+)', t, re.M)},
             'micro': {k: int(a) for k, a in re.findall(r'^micro (\S+) (\d+)', t, re.M)}, 'smoke': re.findall(r'^smoke .*$', t, re.M)}
        v.update({k: int(a) for k, a in re.findall(r'^makespan (\w+) (\d+)', t, re.M)}); m = re.search(r'^pair-static (\d+)', t, re.M)
        if m: v['static'] = int(m[1])
        r[n] = v
    return r

# cycles: measured on a chip (RP2354, published with the picoem emulator), RP2350 datasheet 3.7.4.9.7, or the timing model where neither exists
MICRO = {'single_adds': (7, 'chip'), 'back_to_back_alu': (14, 'chip'), 'nop_chain_8': (11, 'chip'), 'push_2_min_cost': (10, 'chip'), 'backward_branch_small': (13, 'chip'), 'backward_branch_large': (13, 'chip'),
         'ldr_ldr_same_bank': (9, 'chip'), 'ldr_ldr_diff_bank': (9, 'chip'), 'ldm_8_reg': (17, 'chip'), 'ldr_single': (7, 'chip'), 'str_x4_sio': (10, 'chip'), 'loop_aligned': (300, 'datasheet'), 'loop_at_2_mod_4': (300, 'datasheet'),
         'loop_with_mov': (300, 'datasheet'), 'add_mla_mov': (4, 'datasheet'), 'vadd_dependent_x16': (31, 'model'), 'vadd_interleaved_x16': (16, 'model'), 'mla_chain_x8': (8, 'model'), 'vmla_same_acc_x8': (22, 'model')}
def pct(a, b): return f'{a / b - 1:+7.1%}'
def compare(hw, sim, board):
    H, S = load(hw), load(sim); B0 = f'{board:>8s}'
    if not H: sys.exit(f'no successful runs in {hw}')
    print(f'\n{board.upper()} AGAINST CO-SIMULATION ("diff": {board} / simulation - 1)')
    if 'smoke' in H: print('\nSmoke test'); [print('  ' + l[6:]) for l in H['smoke']['smoke']]
    if 'fine_banks' in H:
        print(f'\nMigration latency in cycles, both cores live  {B0} avg (min-max)   simulated avg (min-max)     diff')
        for k, (n, a, lo, hi) in H['fine_banks']['lat'].items(): s = S['fine_banks']['lat'][k]; print(f'  {k:10s} {n:6d} migrations {"":16s}{a:5d} ({lo}-{hi}){"":10s}{s[1]:5d} ({s[2]}-{s[3]}){"":8s}{pct(a, s[1])}')
    for n, title in (('fine_banks', 'every call a coroutine'), ('base_q100_am', 'coarse coroutines, as scheduled')):
        if n in H and n in S:
            print(f'\nTask times alone, {title} ({n}), cycles\n  {"task":10s}{"Arm":>12s}{"sim":>12s}{"diff":>9s}{"RISC-V":>15s}{"sim":>12s}{"diff":>9s}')
            for k, (a, r) in H[n]['task'].items(): x, y = S[n]['task'][k]; print(f'  {k:10s}{a:12d}{x:12d}  {pct(a, x)}{r:15d}{y:12d}  {pct(r, y)}')
    for c, isa in (('aa', 'Arm'), ('rr', 'RISC-V')):
        n = 'base_q100_' + c
        if n in H and n in S: print(f'\nTask times alone, ordinary functions, {isa}: ' + ', '.join(f'{k} {pct(v, S[n]["pair"][k]).strip()}' for k, v in H[n]['pair'].items()))
    def rows(D):
        o = {}
        for n in D:
            if n.endswith('_am') and n[:-3] + '_aa' in D and 'clock' in D[n]: u = min(D[n[:-3] + e]['static'] for e in ('_aa', '_rr') if n[:-3] + e in D); o[n[:-3]] = {**{k: D[n][k] for k in ('static', 'learn', 'clock') if k in D[n]}, 'uniform': u}
        return o
    A, B = rows(H), rows(S); names = sorted((n for n in A if n in B), key=lambda n: (re.sub(r'\d', '', n), n))
    if names:
        print(f'\nFinish times in million cycles. clock: scheduler with progress clock on the mixed pair; uniform: better identical pair\n  {"workload":11s}{"clock":>8s}{"sim":>8s}{"diff":>9s}{"uniform":>9s}{"sim":>8s}{"diff":>9s}   clock vs uniform: {B0}   sim')
        for n in names: a, b = A[n], B[n]; print(f'  {n:11s}{a["clock"] / 1e6:8.3f}{b["clock"] / 1e6:8.3f}  {pct(a["clock"], b["clock"])}{a["uniform"] / 1e6:9.3f}{b["uniform"] / 1e6:8.3f}  {pct(a["uniform"], b["uniform"])}{"":20s}{pct(a["clock"], a["uniform"])} {pct(b["clock"], b["uniform"])}')
        for g, t in (('mix', 'six tasks'), ('three', 'three tasks'), ('int', 'integer tasks'), ('float', 'floating-point tasks')):
            G = [n for n in names if re.fullmatch(g + r'\d', n)]
            if G: print(f'  median of {len(G)} workloads, {t}: ' + '; '.join(f'{x} vs {y} {board} {st.median(A[n][x] / A[n][y] - 1 for n in G):+.1%}, sim {st.median(B[n][x] / B[n][y] - 1 for n in G):+.1%}' for x, y in (('clock', 'uniform'), ('clock', 'static'))))
        print('  Full table: python analysis/cosim_table.py results/raw/hw   (needs scipy)')
    if 'micro' in H:
        print(f'\nCortex-M33 timing micro-tests, cycles   {B0}  expected  source'); off = 0
        for k, v in H['micro']['micro'].items(): e, src = MICRO[k]; off += v != e; print(f'  {k:38s}{v:8d}{e:10d}  {src}{"" if v == e else "   <-- differs"}')
        print(f'  {off} of {len(H["micro"]["micro"])} differ' + ('' if not off else ': the timing model of the co-simulator needs a closer look there'))

def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter); p.add_argument('kits', nargs='*', type=int, choices=[[], *KITS]); p.add_argument('--port'); p.add_argument('--log', action='append'); p.add_argument('--compare', action='store_true')
    p.add_argument('--out', default=os.path.join(RAW, 'hw')); p.add_argument('--sim', default=os.path.join(RAW, 'cosim')); p.add_argument('--label', default='board', help='name of the measured side in the tables'); a = p.parse_args()
    if a.log: [save(open(f, errors='replace').read().replace('\r', ''), a.out) for f in a.log]
    elif not a.compare:
        try: import serial
        except ImportError: sys.exit('pyserial is missing: python -m pip install pyserial')
        if a.port: save(read(a.port, False), a.out)
        else:
            kits = a.kits or list(KITS)
            for i, k in enumerate(kits): flash(KITS[k]); time.sleep(1); dev = wait('the serial port (the runs come first, up to 30 s)', port, 120); save(read(dev, i + 1 < len(kits)), a.out)
    compare(a.out, a.sim, a.label)
if __name__ == '__main__': main()

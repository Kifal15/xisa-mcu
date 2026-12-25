"""The three worked loop examples of RP2350 datasheet 3.7.4.9.7 (299, 300, 300 cycles), the 4-cycle ADD/MLA/MOV and the FP chains.
The last FP result delay is not consumed, so 16 dependent VADD take 31 and 8 VMLA take 22 cycles of the integer core."""
import struct, subprocess, os
B=os.environ.get('PICOEM_RUN',os.path.join(os.path.dirname(os.path.abspath(__file__)),'../target/release/m33run')).replace('release/m33run','release/mbox')
def asm(body):
    s='.syntax unified\n.thumb\n ldr r0,=0xE000EDFC\n ldr r1,=0x01000000\n str r1,[r0]\n ldr r0,=0xE000ED88\n ldr r1,=0x00F00000\n str r1,[r0]\n ldr r7,=0xE0001000\n movs r1,#1\n str r1,[r7]\n ldr r6,=0x20040000\n vmov s0,r1\n vmov s1,r1\n vmov s2,r1\n movs r2,#3\n movs r4,#3\n movs r0,#5\n movs r3,#1\n nop.w\n b.w go\n .balign 16\ngo: ldr.w r8,[r7,#4]\n nop.w\n nop.w\n nop.w\n'+body+'\n nop.w\n ldr.w r9,[r7,#4]\n nop.w\n sub.w r9,r9,r8\n str.w r9,[r6,#16]\n movs r1,#1\n str r1,[r6,#4]\nx: b x\n.pool\n'
    open('/tmp/l.s','w').write(s); subprocess.check_call('arm-none-eabi-as -mcpu=cortex-m33 -mfpu=fpv5-sp-d16 /tmp/l.s -o /tmp/l.o && arm-none-eabi-objcopy -O binary /tmp/l.o /tmp/l.bin',shell=True)
    return [int(subprocess.run([B,'/tmp/l.bin'],capture_output=True,text=True,env=dict(os.environ,**e)).stdout) for e in ({'XB_M33_TIMING':'crate'},{'XB_M33_TIMING':'ds'})]
z=asm('')
T=[('loop aligned to subs @4',' .balign 4\n movs r3,#1\n movs r5,#100\n1: subs r5,r5,#1\n bne 1b',300),
('subs at 2 mod 4',' .balign 4\n movs r5,#100\n1: subs r5,r5,#1\n bne 1b',300),
('with mov between',' .balign 4\n movs r5,#100\n1: subs r5,r5,#1\n mov r1,r2\n bne 1b',300),
('add/mla/mov',' add.w r2,r0,r1,lsl #23\n mla r3,r4,r5,r2\n mov.w r9,r3',4),
('16 dependent vadd','\n'.join([' vadd.f32 s0,s0,s1']*16),31),('16 interleaved vadd','\n'.join([' vadd.f32 s0,s0,s1\n vadd.f32 s2,s2,s1']*8),16),
('8 mla chain','\n'.join([' mla r0,r1,r2,r3\n mla r3,r1,r2,r0']*4),8),('8 vmla same acc','\n'.join([' vmla.f32 s0,s1,s2']*8),22)]
print('%-26s %9s %6s %9s'%('sequence','datasheet','crate','ds model'))
for n,b,w in T:
    v=asm(b); print('%-26s %9d %6d %9d'%(n,w,v[0]-z[0],v[1]-z[1]))

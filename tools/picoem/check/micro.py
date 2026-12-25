"""Rebuild picoem's silicon cycle-oracle cases (same halfwords, same addresses) and run them on the model.
Per-iteration cost = (cycles(K=201) - cycles(K=101)) / 100. Silicon values: picoem repository, RP2354, DWT CYCCNT."""
import struct, subprocess, os, sys
STUB=[0xB5F0,0x4D09,0x6828,0x2800,0xD0FC,0x2000,0x6028,0x68AE,0x68EF,0x4C06,0x2000,0x6020,0x47B0,0x3F01,0xD1FC,0x6820,0x6128,0x2001,0x6068,0xE7ED]
def b(i): return 0xE000|(i&0x7FF)
def back(n): return [b(n),b(n)]+[0xBF00]*n+[b(-n-3)]
C={'single_adds':([0x1840],7),'back_to_back_alu':([0x1840]*8,14),'nop_chain_8':([0xBF00]*8,11),'push_2_min_cost':([0xB403,0xBC03],10),
'backward_branch_small':(back(10),13),'backward_branch_large':(back(150),13),
'ldr_ldr_same_bank':([0x4901,0x6808,0x4770,0xBF00,0x0200,0x2000],9),'ldr_ldr_diff_bank':([0x4901,0x6808,0x4770,0xBF00,0x0204,0x2000],9),
'ldm_8_reg':([0x4801,0xE890,0x1F0E,0x4770,0x0200,0x2000],17),'ldr_single':([0x6808],7),'str_x4_sio':([0x6008]*4,10)}
RUN=os.environ.get('PICOEM_RUN',os.path.join(os.path.dirname(os.path.abspath(__file__)),'../target/release/m33run'))
MB=0x20040000; RES=0x20000000+0x80000-0x80
def run(seq,k,name,env):
    m=bytearray(0x42000)
    def hw(a,l):
        for i,x in enumerate(l): struct.pack_into('<H',m,a-0x20000000+2*i,x)
    r1=0xD0000054 if 'sio' in name else 0x20000200
    # entry: r1 = data address, jump into the stub at 0x20000100; the stub polls GO (=1) and loops K times
    e=open(os.path.join(os.path.dirname(os.path.abspath(__file__)),'entry.bin'),'rb').read().replace(struct.pack('<I',0x12345679),struct.pack('<I',r1))
    m[:len(e)]=e
    hw(0x20000100,STUB); struct.pack_into('<II',m,0x100+40,MB,0xE0001004)
    hw(0x20001000,seq+[0x4770])
    # after writing CYCLES the stub sets DONE at MB+4: the result record below reads the mailbox
    struct.pack_into('<4I',m,0x40000,1,0,0x20001001,k)
    f='/tmp/micro.bin'; open(f,'wb').write(m)
    e=dict(os.environ,**env); o=subprocess.run([RUN.replace('release/m33run','release/mbox'),f],capture_output=True,text=True,env=e).stdout
    return int(o)
if __name__=='__main__':
    print('%-24s %7s %7s %9s'%('case','silicon','crate','datasheet'))
    bad=[0,0]
    for n,(s,hwv) in C.items():
        v=[(run(s,201,n,e)-run(s,101,n,e))/100 for e in ({'XB_M33_TIMING':'crate'},{'XB_M33_TIMING':'ds'})]
        bad[0]+=v[0]!=hwv; bad[1]+=v[1]!=hwv
        print('%-24s %7d %7g %9g'%(n,hwv,*v))
    print('mismatches:',bad)

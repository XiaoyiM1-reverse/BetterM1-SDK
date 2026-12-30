"""Run TinyUSB and the ARM polling DCD with a synthetic exclusive lease only."""
import struct
import subprocess
import sys
from pathlib import Path
import unicorn as uc
from unicorn.arm_const import UC_ARM_REG_CPSR, UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_R0

HERE=Path(__file__).resolve().parent
CDC=HERE.parent/'cdc_physical'
sys.path.insert(0,str(CDC))
import bus


def run(blob,case,grant=True,fail=False):
    class Model:
        def io_read(self,a,n):
            raise AssertionError(hex(a))
    m=Model()
    cpu=m.cpu=uc.Uc(uc.UC_ARCH_ARM,uc.UC_MODE_ARM)
    m.read_bytes=cpu.mem_read
    for a,n in [(0x15e4000,65536),(0x415e4000,65536),(0x7ff01000,4096),(0x196000,4096)]:
        cpu.mem_map(a,n)
    off=struct.unpack_from('<I',blob,28)[0]
    for i in range(2):
        kind,pos,a,_,size=struct.unpack_from('<5I',blob,off+32*i)
        assert kind==1
        cpu.mem_write(a,blob[pos:pos+size])
    state={};results={};ticks=0;delays=0
    if grant: bus.install(m,case,results,state)
    def service(cpu,a,n,_):
        nonlocal ticks,delays
        assert cpu.reg_read(UC_ARM_REG_CPSR)&255==19
        if a==0x7ff01000: value=0x484f5354 if grant else 0
        elif a==0x7ff01004:
            ticks+=1
            value=30001 if state.get('complete') else ticks//10
        elif a==0x7ff01008:
            state['finish']=True
            value=0
        else:
            assert cpu.reg_read(UC_ARM_REG_R0)==1
            delays+=1
            value=int(fail)
        cpu.reg_write(UC_ARM_REG_R0,value)
        cpu.reg_write(uc.arm_const.UC_ARM_REG_PC,cpu.reg_read(UC_ARM_REG_LR))
    for a in [0x7ff01000,0x7ff01004,0x7ff01008,0x1967ec]:
        cpu.hook_add(uc.UC_HOOK_CODE,service,begin=a,end=a)
    cpu.reg_write(UC_ARM_REG_CPSR,19)
    cpu.reg_write(UC_ARM_REG_SP,0x415f4000)
    cpu.reg_write(UC_ARM_REG_LR,0x7ff01100)
    cpu.emu_start(0x15e4000,0x7ff01100,count=5000000)
    rc=cpu.reg_read(UC_ARM_REG_R0)
    assert cpu.reg_read(uc.arm_const.UC_ARM_REG_PC)==0x7ff01100 and cpu.reg_read(UC_ARM_REG_SP)==0x415f4000
    print(case,grant,fail,hex(rc),delays,state,results)
    if not grant: assert rc==0xffffffff and not delays
    elif fail: assert rc in (0xfffffffb,0xfffffff9) and delays==1
    else: assert not rc and delays and state['finish'] and results[case]['bytes_echoed']==1025


if __name__=='__main__':
    if not __debug__: raise SystemExit('assertions required')
    out=HERE.parents[1]/'out/hosted-model-only'
    subprocess.run([sys.executable,CDC/'app/build.py','--hosted-model','--vid','0xfffe',
                    '--pid','0x0cdc','--run-ms','30000','--out-dir',out],check=True)
    blob=(out/'TEST.ELF').read_bytes()
    run(blob,'normal',False)
    run(blob,'normal')
    run(blob,'mbr')
    run(blob,'normal',True,True)

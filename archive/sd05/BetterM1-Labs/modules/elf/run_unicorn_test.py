"""Execute both loader and module as ARM926 code, in isolated model RAM."""
import os, subprocess as sp
from pathlib import Path
import struct, zlib
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm_const import (UC_CPU_ARM_926, UC_ARM_REG_R0, UC_ARM_REG_R1,
    UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_R4, UC_ARM_REG_R11,
    UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_PC)

here = Path(__file__).resolve().parent
base = here.parents[2]
out = here.parents[1]/'out'/'module'
out.mkdir(parents=True,exist_ok=True)
for key in ('TEMP','TMP','TMPDIR'): os.environ[key]=str(out)
sdk = base/'BetterM1-SDK'
loader = base/'YILoader'/'module'
elf = sdk/'middleware/elf'
log = sdk/'services/log'
def build(name,*args):
    sp.run(['arm-none-eabi-gcc','-mcpu=arm926ej-s','-marm','-Os','-Wall','-Wextra','-Werror',
            '-ffreestanding','-nostdlib','-Wl,--build-id=none','-I',loader,'-I',elf,'-I',log/'include',
            *args,'-o',out/name],cwd=here,check=True)

build('TEST.ELF','module_entry.c','-T','module.ld')
build('runner.elf','runner.c','invoke.S',loader/'module_loader.c',elf/'elf_loader.c',log/'src/log.c',
      '-Wl,-Ttext=0x100000,-e,run','-lgcc')
sp.run(['arm-none-eabi-objcopy','-O','binary',out/'runner.elf',out/'runner.bin'],check=True)
image=(out/'TEST.ELF').read_bytes()
entry=struct.unpack_from('<I',image,24)[0]
start=struct.unpack_from('<I',(out/'runner.elf').read_bytes(),24)[0]
cpu=Uc(UC_ARCH_ARM,UC_MODE_ARM)
cpu.ctl_set_cpu_model(UC_CPU_ARM_926)
cpu.mem_map(0x100000,0x120000)
cpu.mem_map(0x15e2000,0x5000)
cpu.mem_write(0x100000,(out/'runner.bin').read_bytes())
cpu.mem_write(0x200000,image)
cpu.mem_write(0x15e2000,b'\xcc'*0x5000)
hits=[]
cpu.hook_add(UC_HOOK_CODE,lambda u,a,n,_:hits.append(u.reg_read(UC_ARM_REG_SP)),begin=entry,end=entry)
if not __debug__: raise RuntimeError('Assertions required')
for mode,status,rc in [(0,0,42),(0,0,42),(1,0,-12),(2,1,None),(3,4,None),
                       (4,3,None),(5,4,None),(6,2,None),(7,0,42),(8,3,None),(0,0,42)]:
    payload=image.ljust({7:65536,8:65537}.get(mode,0),b'\0')
    cpu.mem_write(0x200000,payload)
    hits.clear()
    cpu.mem_write(0x211000,b'\xcd'*4+bytes(12))
    for reg,v in zip([UC_ARM_REG_R0,UC_ARM_REG_R1,UC_ARM_REG_R2,UC_ARM_REG_R3,UC_ARM_REG_SP,UC_ARM_REG_LR],
                     [len(payload),zlib.crc32(payload) ^ int(mode==4),mode,0x211000,0x1ff000,0x1ff100]):
        cpu.reg_write(reg,v)
    for i in range(UC_ARM_REG_R4,UC_ARM_REG_R11+1): cpu.reg_write(i,i+123)
    cpu.emu_start(start,0x1ff100,count=30000000)
    assert cpu.reg_read(UC_ARM_REG_PC)==0x1ff100 and cpu.reg_read(UC_ARM_REG_SP)==0x1ff000
    assert all(cpu.reg_read(i)==i+123 for i in range(UC_ARM_REG_R4,UC_ARM_REG_R11+1))
    actual=cpu.reg_read(UC_ARM_REG_R0)
    data=cpu.mem_read(0x211000,9)
    print(mode,actual,hits,data)
    skipped=mode in (2,4,6,8)
    expected=b'\xcd'*4 if rc is None else struct.pack('<i',rc)
    assert actual==status and data==expected+(bytes(5) if skipped else b'hello')
    assert hits==([] if skipped else [0x15e6fe0])

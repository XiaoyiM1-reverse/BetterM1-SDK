"""Execute the exact guest without the host model's 100M instruction budget."""
from pathlib import Path
import struct
import sys
import unicorn as u
from unicorn.arm_const import UC_ARM_REG_CPSR, UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_R0, UC_ARM_REG_PC
from edge import LIMIT, CTRL


def check(path):
    elf = path.read_bytes()
    cpu = u.Uc(u.UC_ARCH_ARM, u.UC_MODE_ARM)
    for base, size in [(0x015e4000,4096),(0x415e4000,65536),(0x22810000,4096),(0x10000,4096)]:
        cpu.mem_map(base, size)
    phoff, = struct.unpack_from('<I',elf,28)
    for i in range(2):
        kind, off, addr, _, length = struct.unpack_from('<5I',elf,phoff+32*i)
        assert kind == 1
        cpu.mem_write(addr, elf[off:off+length])
    cpu.mem_write(0x10000,struct.pack('<5I',1,20,0,0,0))
    cpu.mem_write(0x22810050,struct.pack('<I',CTRL[1]))
    cpu.mem_protect(0x22810000,4096,u.UC_PROT_READ)
    # Advance COUNT between bounded instruction slices rather than calling
    # into Python for every read. No change to the tested machine code.
    for reg, value in [(UC_ARM_REG_CPSR,19),(UC_ARM_REG_SP,0x415f4000),
                       (UC_ARM_REG_LR,0x10100),(UC_ARM_REG_R0,0x10000)]:
        cpu.reg_write(reg,value)
    pc = 0x015e4000
    for tick in range(1,100001):
        cpu.mem_write(0x22810054,struct.pack('<I',tick))
        cpu.emu_start(pc,0x10100,count=8192)
        pc = cpu.reg_read(UC_ARM_REG_PC)
        if pc == 0x10100:
            break
    assert pc == 0x10100 and cpu.reg_read(UC_ARM_REG_R0) == 0xfffffffc
    w = struct.unpack('<63I',cpu.mem_read(0x415e5000,252))
    assert w[3:11] == (19,19,CTRL[1],CTRL[1],LIMIT,0,8,0)
    assert w[11] == LIMIT-w[13] and w[12] == w[14] == 0 and w[13] in (tick,tick-1)
    assert list(w[15:47]) == sorted(w[15:47]) and w[46] == w[13] and not any(w[47:])
    print('limit OK', w[7], 'reads')


if __name__ == '__main__' and __debug__:
    check(Path(sys.argv[1]))

"""Exercise the actual packaged bytes, mocking OEM calls and CDC, not hardware."""
from hashlib import sha256
from struct import pack, unpack
from zlib import crc32
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm_const import (UC_CPU_ARM_926, UC_ARM_REG_LR, UC_ARM_REG_PC,
                               UC_ARM_REG_SP, UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_CPSR)
from build import BIN, symbols

LOW, RW, HIGH = 0x015da000, 0x415da000, 0xc15da000
STOP, SP = 0x01600000, 0x415f4000
sy = symbols()
image = BIN.read_bytes()


def machine():
    cpu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    cpu.ctl_set_cpu_model(UC_CPU_ARM_926)
    cpu.mem_map(0, 0x4000)
    for base in (LOW, RW, HIGH):
        cpu.mem_map(base, 0x20000)
        cpu.mem_write(base, image)
    cpu.reg_write(UC_ARM_REG_CPSR, 0x13)
    return cpu


def call(cpu, addr, r0=0, r1=0, sp=SP):
    for reg, val in ((UC_ARM_REG_R0,r0), (UC_ARM_REG_R1,r1), (UC_ARM_REG_SP,sp), (UC_ARM_REG_LR,STOP)):
        cpu.reg_write(reg,val)
    cpu.emu_start(addr, STOP, count=3000000)
    assert cpu.reg_read(UC_ARM_REG_PC) == STOP and cpu.reg_read(UC_ARM_REG_SP) == sp
    return cpu.reg_read(UC_ARM_REG_R0)


def boot(case):
    cpu = machine()
    calls = []
    if case == 'corrupt':
        cpu.mem_write(RW+0xa000, bytes([image[0xa000] ^ 1]))
    if case == 'masked':
        cpu.reg_write(UC_ARM_REG_CPSR, 0x93)

    def stub(uc, addr, size, name):
        calls.append(name)
        a, b = uc.reg_read(UC_ARM_REG_R0), uc.reg_read(UC_ARM_REG_R1)
        ret = 0
        if name == 'cache':
            assert (a,b) == (LOW, LOW+len(image)-1)
        elif name == 'create':
            args = unpack('<8I', uc.mem_read(a,32))
            assert args == (0,0x21,sy['task'],0x13,8192,0,0,sy['single_host']+32)
            ret = 501 if case == 'bad_id' else 17
        elif name == 'start':
            assert (a,b) == (17,0)
            ret = int(case == 'start_fail')
        elif name == 'drop':
            assert a == 17
        elif name == 'main':
            assert uc.reg_read(UC_ARM_REG_SP) == SP
        uc.reg_write(UC_ARM_REG_R0,ret)
        uc.reg_write(UC_ARM_REG_PC,uc.reg_read(UC_ARM_REG_LR))

    for addr,name in ((0x2ce8,'cache'), (0x2eac,'create'), (0x312c,'start'),
                      (0x3048,'drop'), (sy['main'],'main'), (0x32a0,'exit')):
        cpu.hook_add(UC_HOOK_CODE,stub,name,addr,addr)
    assert call(cpu,HIGH+32,sp=RW+0x20000) == int(case == 'ok')
    if case == 'ok':
        assert not call(cpu,HIGH+32,sp=RW+0x20000)
        call(cpu,sy['task'],sp=sy['single_host']+8224)
    expected = {'ok':['create','start','cache','main','exit'], 'bad_id':['create'],
                'start_fail':['create','start','drop'], 'corrupt':[], 'masked':[]}
    assert calls == ['cache'] + expected[case]


def foreground(client_check=None):
    cpu = machine()
    rx,tx = bytearray(),bytearray()
    seq = 0

    def cdc(uc, addr, size, name):
        p,n = uc.reg_read(UC_ARM_REG_R0),uc.reg_read(UC_ARM_REG_R1)
        ret = int(name == 'connected')
        if name == 'read' and rx:
            ret = min(n,len(rx))
            uc.mem_write(p,bytes(rx[:ret]))
            del rx[:ret]
        if name == 'write':
            ret = min(n,31)
            tx.extend(uc.mem_read(p,ret))
        uc.reg_write(UC_ARM_REG_R0,ret)
        uc.reg_write(UC_ARM_REG_PC,uc.reg_read(UC_ARM_REG_LR))

    for name in ('connected','read','write','flush'):
        addr = sy['m1_cdc_'+name]
        cpu.hook_add(UC_HOOK_CODE,cdc,name,addr,addr)

    def frame(cmd,data):
        head = b'YL\1'+pack('<BHH',cmd,seq,len(data))+data
        return head+pack('<I',crc32(head))

    def request(cmd,data=b'',rc=0):
        nonlocal seq
        seq += 1
        rx.extend(frame(cmd,data))
        for _ in range(12):
            assert call(cpu,sy['debug_service'],seq)
            if len(tx)>=8 and len(tx)==12+int.from_bytes(tx[6:8],'little'):
                body = bytes(tx[9:-4])
                assert not rx and tx == frame(cmd|128,bytes([rc])+body)
                tx.clear()
                return body
        raise AssertionError('missing response')

    call(cpu,sy['demo_init'],123,0)
    if client_check:
        return client_check(rx, tx, lambda now: call(cpu,sy['debug_service'],now))
    assert request(0x20) == b'YL02'
    data = bytes(range(256))*32
    begin = pack('<BI',0,len(data))+sha256(data).digest()
    request(0x21,begin)
    for i in range(0,len(data),124):
        request(0x22,pack('<I',i)+data[i:i+124])
    request(0x23)
    assert b''.join(request(0x24,pack('<BI',0,i)) for i in range(0,len(data),124)) == data
    request(0x21,begin)
    request(0x25)
    request(0x24,bytes(5),2)
    for hit,watch in enumerate((0,1,3,6),1):
        magic,build,session,h,state,result,point,line,value,ms = unpack('<4sIIIBiIIII',request(0x30))
        assert (magic,session,h,state,result,point,value) == (b'DBG2',123,hit,2,0,hit-1,watch)
        request(0x31 if hit == 1 else 0x32 if hit < 4 else 0x33,pack('<III',build,session,h))
    print(f'ARM926 OK: 5 boot cases; fixed stack; {seq} requests; RAM 8192, abort, DBG2 step/exit')


if __name__ == '__main__':
    if not __debug__:
        raise RuntimeError('enable Python assertions')
    assert len(image)==0x1a020 and not sum(unpack('<26632I',image)) & 0xffffffff
    assert unpack('<5I',image[:20]) == (0x4c50314d,1,len(image),HIGH,HIGH+32)
    for case in ('ok','masked','corrupt','bad_id','start_fail'):
        boot(case)
    foreground()

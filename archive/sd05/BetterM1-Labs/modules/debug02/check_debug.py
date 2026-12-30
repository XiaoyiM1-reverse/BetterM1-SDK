"""ARM926 foreground test. Stub only the CDC boundary; no USB hardware."""
from hashlib import sha256
from pathlib import Path
from struct import pack, unpack, unpack_from
import subprocess
import zlib
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm_const import (UC_CPU_ARM_926, UC_ARM_REG_LR, UC_ARM_REG_PC,
                               UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_SP)

OUT = Path(__file__).resolve().parent / 'out'
SP, STOP = 0x415f4000, 0x015ee000
BUILD, SESSION = 0x02000001, 0x10203040


def frame(kind, seq, data):
    head = b'YL\1' + pack('<BHH', kind, seq, len(data)) + data
    return head + pack('<I', zlib.crc32(head))


def run():
    blob = (OUT / 'DEBUG.ELF').read_bytes()
    symbols = {}
    for line in subprocess.check_output(['arm-none-eabi-nm', OUT / 'DEBUG.debug.elf'], text=True).splitlines():
        fields = line.split()
        if len(fields) == 3:
            symbols[fields[2]] = int(fields[0], 16)
    cpu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    cpu.ctl_set_cpu_model(UC_CPU_ARM_926)
    cpu.mem_map(0x015e4000, 0xa000)
    cpu.mem_map(0x415ee000, 0x6000)
    cpu.mem_write(SP-8192, b'\xa5'*8192)
    entry, ph = unpack_from('<II', blob, 24)
    assert entry == 0x015e4000 and unpack_from('<H', blob, 44)[0] == 2
    for i, (base, end, perms) in enumerate(((entry, STOP, 5), (0x415ee000, SP-8224, 6))):
        kind, off, addr, phys, size, mem, flags, _ = unpack_from('<8I', blob, ph+32*i)
        assert kind == 1 and flags == perms and addr == phys == base and addr + mem <= end
        cpu.mem_write(addr, blob[off:off+size])
    rx, tx = bytearray(), bytearray()
    connected, writes, now, seq = True, 0, 0xfffff000, 0

    def mock(uc, address, size, name):
        nonlocal writes
        p, n = uc.reg_read(UC_ARM_REG_R0), uc.reg_read(UC_ARM_REG_R1)
        if name == 'm1_cdc_connected':
            ret = int(connected)
        elif name == 'm1_cdc_read':
            ret = min(n, len(rx))
            if ret:
                uc.mem_write(p, bytes(rx[:ret]))
                del rx[:ret]
        elif name == 'm1_cdc_write':
            writes += 1
            ret = min(n, (0, 5, 61)[writes % 3])
            tx.extend(uc.mem_read(p, ret))
        else:
            ret = 0
        uc.reg_write(UC_ARM_REG_R0, ret)
        uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))

    for name in ('m1_cdc_connected', 'm1_cdc_read', 'm1_cdc_write', 'm1_cdc_flush'):
        cpu.hook_add(UC_HOOK_CODE, mock, name, symbols[name], symbols[name])

    def call(name='debug_service'):
        cpu.reg_write(UC_ARM_REG_SP, SP)
        cpu.reg_write(UC_ARM_REG_R0, SESSION if name == 'demo_init' else now & 0xffffffff)
        cpu.reg_write(UC_ARM_REG_R1, now & 0xffffffff)
        cpu.reg_write(UC_ARM_REG_LR, STOP)
        cpu.emu_start(symbols[name], STOP, count=3000000)
        assert cpu.reg_read(UC_ARM_REG_PC) == STOP and cpu.reg_read(UC_ARM_REG_SP) == SP
        return cpu.reg_read(UC_ARM_REG_R0)

    def request(kind, data=b'', rc=0):
        nonlocal seq
        seq += 1
        rx.extend(frame(kind, seq, data))
        for _ in range(20):
            assert call()
            if len(tx) >= 8 and len(tx) >= 12 + unpack_from('<H', tx, 6)[0]:
                assert not rx and tx == frame(kind | 128, seq, bytes([rc])+tx[9:-4])
                body = bytes(tx[9:-4])
                tx.clear()
                assert not rc or not body
                return body
        raise AssertionError('missing reply')

    def token(hit):
        return pack('<III', BUILD, SESSION, hit)

    def status(hit, state, cmd=0x30):
        body = request(cmd, token(hit) if cmd != 0x30 else b'')
        magic, build, session, h, s, result, point, line, watch, elapsed = unpack('<4sIIIBiIIII', body)
        assert (magic, build, session, h, s, result) == (b'DBG2', BUILD, SESSION, hit, state, 0)
        assert not point or line > 0
        return point, watch, elapsed

    call('demo_init')
    assert status(1, 2) == (0, 0, 0)
    now += 3600000
    assert status(1, 2) == (0, 0, 3600000)
    request(0x30, b'x', 1)
    request(0x31, b'', 1)
    for i in (0, 4, 8):
        bad = bytearray(token(1))
        bad[i] ^= 1
        request(0x31, bad, 2)
    status(1, 1, 0x31)
    assert status(2, 2)[:2] == (1, 1)
    request(0x33, token(1), 2)
    assert request(0x20) == b'YL02'
    data = bytes(range(256))*16
    begin = pack('<BI', 0, len(data))+sha256(data).digest()
    request(0x21, begin)
    for i in range(0, len(data), 124):
        request(0x22, pack('<I', i)+data[i:i+124])
    request(0x23)
    request(0x21, begin)
    now += 9999
    status(2, 2)
    now += 1
    request(0x22, pack('<I', 0)+b'x', 2)
    assert b''.join(request(0x24, pack('<BI', 0, i)) for i in range(0, len(data), 124)) == data
    for hit, point, watch in ((2, 2, 3), (3, 3, 6)):
        status(hit, 1, 0x32)
        assert status(hit+1, 2)[:2] == (point, watch)
    status(4, 1, 0x31)
    status(5, 3)
    now += 4999
    status(5, 3)
    now += 1
    assert not call()
    call('demo_init')
    status(1, 1, 0x31)
    status(2, 1, 0x31)
    for _ in range(3):
        assert call()
    status(3, 3)
    status(3, 5, 0x33)
    now += 250
    assert not call()
    call('demo_init')
    status(1, 5, 0x33)
    now += 250
    assert not call()
    call('demo_init')
    assert call()
    connected = False
    assert call()
    now += 29999
    assert call()
    now += 1
    assert not call()
    used = len(bytes(cpu.mem_read(SP-8192, 8192)).lstrip(b'\xa5'))
    assert used < 8192
    print(f'ARM926 OK: {seq} requests, 4096-byte RAM, 1h pause/wrap, step, timeout, exit; sampled stack {used} B')


if __name__ == '__main__':
    run()

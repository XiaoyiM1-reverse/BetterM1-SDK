"""Run linked ARM EasyLogger against a short-writing, stalling CDC boundary."""
from pathlib import Path
from struct import pack, unpack_from
import subprocess
import zlib
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm_const import (UC_CPU_ARM_926, UC_ARM_REG_LR, UC_ARM_REG_PC,
                               UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_SP)

OUT = Path(__file__).resolve().parent / 'out'
SP, STOP = 0x415f4000, 0x015ee000


def frame(kind, seq, data=b''):
    head = b'YL\1' + pack('<BHH', kind, seq, len(data)) + data
    return head + pack('<I', zlib.crc32(head))


def run():
    image = OUT / 'LOGGER.ELF'
    blob = image.read_bytes()
    symbols = {}
    for line in subprocess.check_output(['arm-none-eabi-nm', OUT / 'LOGGER.debug.elf'], text=True).splitlines():
        fields = line.split()
        if len(fields) == 3:
            symbols[fields[2]] = int(fields[0], 16)
    cpu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    cpu.ctl_set_cpu_model(UC_CPU_ARM_926)
    cpu.mem_map(0x015e4000, 0xa000)
    cpu.mem_map(0x415ee000, 0x6000)
    cpu.mem_write(SP - 8192, b'\xa5' * 8192)
    entry, ph = unpack_from('<II', blob, 24)
    assert entry == 0x015e4000 and unpack_from('<H', blob, 44)[0] == 2
    for i, (base, end, perms) in enumerate(((entry, STOP, 5), (0x415ee000, SP-8224, 6))):
        kind, off, addr, phys, size, mem, flags, _ = unpack_from('<8I', blob, ph + 32*i)
        assert kind == 1 and flags == perms and addr == phys == base and addr + mem <= end
        cpu.mem_write(addr, blob[off:off+size])
    rx, tx = bytearray(), bytearray()
    connected, writes = True, 0

    def mock(uc, address, size, name):
        nonlocal writes
        p, n = uc.reg_read(UC_ARM_REG_R0), uc.reg_read(UC_ARM_REG_R1)
        if name == 'm1_cdc_connected':
            ret = int(connected)
        elif name == 'm1_cdc_read':
            ret = min(n, len(rx), 7)
            if ret:
                uc.mem_write(p, bytes(rx[:ret]))
                del rx[:ret]
        elif name == 'm1_cdc_write':
            writes += 1
            ret = min(n, (0, 5, 61)[writes % 3])
            if ret:
                tx.extend(uc.mem_read(p, ret))
        elif name == 'm1_cdc_flush':
            ret = 0
        else:
            raise AssertionError(name)
        uc.reg_write(UC_ARM_REG_R0, ret)
        uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))

    for name in ('m1_cdc_connected', 'm1_cdc_read', 'm1_cdc_write', 'm1_cdc_flush',
                 '_malloc_r', '_calloc_r', '_realloc_r', '_sbrk', '_write'):
        if name in symbols:
            cpu.hook_add(UC_HOOK_CODE, mock, name, symbols[name], symbols[name])

    def call(name='logger_step'):
        cpu.reg_write(UC_ARM_REG_SP, SP-8)
        cpu.reg_write(UC_ARM_REG_R0, SP-8)
        cpu.reg_write(UC_ARM_REG_R1, SP-4)
        cpu.reg_write(UC_ARM_REG_LR, STOP)
        cpu.emu_start(symbols[name], STOP, count=200000)
        assert cpu.reg_read(UC_ARM_REG_PC) == STOP and cpu.reg_read(UC_ARM_REG_SP) == SP-8
        return cpu.reg_read(UC_ARM_REG_R0)

    assert call('logger_init') == 1
    call('logger_reset')
    rx.extend(frame(1, 0)[:-1] + b'\x00' + frame(1, 1, b'bad') + frame(2, 2))
    for _ in range(15):
        call()
    assert not tx
    for session in (1, 2):
        rx.extend(frame(1, 3) + frame(2, 4, b'abc'))
        expected = frame(129, 3, b'LOGGER')
        tag = f'I/LOGGER   session={session} '.encode()
        # 7-byte reads complete PING on the poll after the first record.
        expected += frame(5, 1, tag + b'seq=1\n') + frame(130, 4, b'abc')
        expected += b''.join(frame(5, i, tag + f'seq={i}\n'.encode()) for i in range(2, 1001))
        expected += frame(5, 1001, tag + b'done=1000 dropped=0\n')
        for _ in range(3500):
            call()
        assert tx == expected, (len(tx), len(expected), tx[:160], expected[:160])
        tx.clear()
        connected = False
        call()
        connected = True
        call()
        assert not tx
    # Discard a partially accepted response on link loss. A stale suffix
    # or automatically restarted logger would corrupt the next HELLO.
    writes = 0
    rx.extend(frame(1, 7))
    call()
    call()
    assert tx == frame(129, 7, b'LOGGER')[:5]
    connected = False
    call()
    tx.clear()
    connected = True
    call()
    assert not tx
    rx.extend(frame(1, 8))
    for _ in range(4):
        call()
    assert tx == frame(129, 8, b'LOGGER') + frame(5, 1, b'I/LOGGER   session=4 seq=1\n')[:5]
    painted = bytes(cpu.mem_read(SP-8192, 8192))
    print('PASS: 2 x 1000 records + summaries, CRC, HELLO gating, PING, stalls, short writes, reconnect;',
          'logger stack watermark', len(painted.lstrip(b'\xa5')))


if __name__ == '__main__':
    if not __debug__:
        raise RuntimeError('requires assertions')
    run()

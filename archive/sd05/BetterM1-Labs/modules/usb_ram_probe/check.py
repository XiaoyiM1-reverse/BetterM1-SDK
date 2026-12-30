"""Execute the card image, stubbing only the seven OEM calls (plus beep)."""
import struct
import unicorn as uc
from unicorn.arm_const import UC_ARM_REG_R0 as R0, UC_ARM_REG_R1 as R1, UC_ARM_REG_PC as PC
from unicorn.arm_const import UC_ARM_REG_LR as LR, UC_ARM_REG_SP as SP, UC_ARM_REG_CPSR as PSR
import build
import sys

if not __debug__:
    raise RuntimeError('assertions required')
tone = '--tone' in sys.argv
s = build.build(tone)
data = (build.out/'M1PLUS.BIN').read_bytes()
assert not sum(struct.unpack(f'<{len(data)//4}I', data)) & 0xffffffff
base, cached, uncached = 0x15da000, 0xc15da000, 0x415da000
slot = s['slot'] + 0x40000000
header = slot + 8256
mode, eject = 0xc146184c, 0xc14ca470
stack, stop = 0x800000, 0x900000
assert struct.unpack_from('<5I', data) == (0x4c50314d, 1, len(data), cached, cached+32)


def run(case):
    cpu = uc.Uc(uc.UC_ARCH_ARM, uc.UC_MODE_ARM)
    for addr in (base, cached, uncached):
        cpu.mem_map(addr, 65536)
        cpu.mem_write(addr, data)
    for addr in (mode & ~4095, eject & ~4095, stack, 0x2000, 0x3000, 0x191000, 0x196000, 0x14e000):
        cpu.mem_map(addr, 4096)
    cpu.reg_write(PSR, 0x1f if case == 'context' else 0x13)
    cpu.reg_write(SP, stack+4096)
    cpu.reg_write(LR, stop)
    calls, reads = [], []
    tick, n = 0xfffffff0, 0
    tcb = 0xc15bc2b0 + 0x74*106
    fields = {0xc09bc0dc: 0xc09b8088, 0xc09b7ee4: 1, 0xc15147b4: 0, 0xc1514787: 0,
              0xc15147c0: 0, 0xc15147b8: 0, 0xc1401123: 0, 0xc14c76d2: 1,
              0xc14c8dcc: 0, 0xc14010d0: 1, 0xc1513908: 0, 0xc14098a0: 0,
              tcb+0x14: s['observe'], tcb+0x23: 8}
    if tone:
        for p in {a & ~4095 for a in fields} | {0x26000}:
            cpu.mem_map(p, 4096)
        for a, v in fields.items():
            cpu.mem_write(a, bytes([v]) if a % 4 else struct.pack('<I', v))

    def write(a, v):
        cpu.mem_write(a, struct.pack('<I', v))

    def words(a, count):
        return struct.unpack(f'<{count}I', cpu.mem_read(a, 4*count))

    def access(c, op, a, size, value, ctx):
        if slot <= a and a+size <= slot+56320 or stack <= a and a+size <= stack+4096:
            return
        assert op == uc.UC_MEM_READ, hex(a)
        if tone and a in fields:
            assert size == (1 if a in (0xc1514787, 0xc1401123, 0xc14c76d2, 0xc14c8dcc, tcb+0x23) else 4)
            return
        if any(v <= a and a+size <= v+len(data) for v in (base, cached)):
            return
        assert (a, size) in ((mode, 4), (eject, 1)), (hex(a), size)
        reads.append(a)
        if case == 'torn' and a == eject:
            write(mode, 4)

    def stub(c, addr, size, ctx):
        nonlocal tick, n
        calls.append(addr)
        r = c.reg_read(R0)
        v = 0
        if addr == 0x2ce8:
            assert r == base and c.reg_read(R1) == base+len(data)-1
        elif addr == 0x2eac:
            assert words(r, 8) == (0, 0x21, s['observe'], 0x13, 8192, 0, 0, slot+32)
            v = 0 if case == 'create' else 106
        elif addr == 0x312c:
            assert r == 106 and c.reg_read(R1) == 0
            v = int(case in ('start', 'delete'))
            if case == 'race':
                write(mode, 4)
        elif addr == 0x3048:
            assert r == 106
            v = int(case in ('delete', 'delerr'))
            if case == 'replug':
                write(mode, 4)
        elif addr == 0x26c8c:
            assert tone and r == s['finish'] and words(c.reg_read(R1), 1) == (106,)
            assert n >= 330 and calls.count(addr) == 1
            write(stack, 106 if case != 'token' else 107)
        elif addr == 0x14ebb4:
            assert r == 2 and (not n or tone and 0x3048 in calls)
        elif addr == 0x191bf0:
            v = tick & 0xffffffff
        elif addr == 0x1967ec:
            if tone and r == 1:
                assert case == 'awake'
                tick += 1
                c.reg_write(R0, 0)
                c.reg_write(PC, c.reg_read(LR))
                return
            assert r == 20
            n += 1
            tick += {'freeze': 0, 'back': -1, 'slow': 30000}.get(case, 20)
            if case == 'guard':
                write(slot, 0)
            if tone and case != 'idle':
                write(mode, 4 if 80 <= n < (100 if case == 'short' else 180) else 0)
                if case == 'other' and n == 90:
                    write(mode, 5)
                if case == 'gap' and n == 280:
                    tick += 250
                if case == 'hold' and n >= 180:
                    write(mode, 4)
                if n == 250 and case in ('page', 'pending', 'card'):
                    write({'page': 0xc09bc0dc, 'pending': 0xc1513908, 'card': 0xc14010d0}[case], int(case=='pending'))
            elif case == 'cycle':
                write(mode, 4 if 50 <= n < 2000 else 0)
                write(eject, int(n >= 1200))
            v = int(case in ('wait', 'race', 'torn'))
        elif addr == 0x32a0:
            c.emu_stop()
            return
        else:
            raise AssertionError(hex(addr))
        c.reg_write(R0, v)
        c.reg_write(PC, c.reg_read(LR))

    cpu.hook_add(uc.UC_HOOK_MEM_READ | uc.UC_HOOK_MEM_WRITE, access)
    for lo, hi in ((0x2000, 0x3fff), (0x26000, 0x26fff), (0x14e000, 0x14efff), (0x191000, 0x196fff)):
        cpu.hook_add(uc.UC_HOOK_CODE, stub, begin=lo, end=hi)
    if case == 'busy':
        write(mode, 4)
    cpu.emu_start(cached+32, stop, count=5000)
    assert cpu.reg_read(PC) == stop and cpu.reg_read(SP) == stack+4096
    early = {'busy': 0, 'context': 0, 'create': 1, 'start': 2, 'delete': 3}
    assert cpu.reg_read(R0) == int(case not in early)
    assert calls.count(0x14ebb4) == int(not tone and case not in early and case != 'race')
    assert calls.count(0x3048) == int(case in ('start', 'delete'))
    if case in early:
        assert words(header, 8)[4] == early[case]
        return
    reads.clear()
    cpu.reg_write(SP, slot+32+8192)
    cpu.reg_write(LR, 0)
    cpu.emu_start(s['observe'], stop, count=2000000)
    assert calls[-1] == 0x32a0 and calls.count(0x32a0) == 1
    magic, version, _, task, state, _, count, gap = words(header, 8)
    assert (magic, version, task) == (0x31525355, 1, 106)
    if tone:
        post = case in ('ok', 'token', 'stale', 'awake', 'wrongtask', 'delerr', 'replug', 'postlost')
        assert calls.count(0x26c8c) == int(post) and 0x14ebb4 not in calls
        if not post or case == 'postlost':
            return
        assert state == 11 and n == 330
        if case == 'stale': tick += 201
        if case == 'awake': cpu.mem_write(tcb+0x23, b'\x02')
        if case == 'wrongtask': write(tcb+0x14, 0)
        for _ in range(2 if case == 'ok' else 1):
            cpu.reg_write(SP, stack+4096)
            cpu.reg_write(LR, stop)
            cpu.reg_write(R0, stack)
            cpu.emu_start(s['finish'], stop, count=20000)
            assert cpu.reg_read(PC) == stop
        assert calls.count(0x3048) == int(case in ('ok', 'delerr', 'replug'))
        assert calls.count(0x14ebb4) == int(case == 'ok')
        return
    assert (state, count) == {'guard': (9, 1), 'slow': (5, 2), 'back': (7, 1),
                              'cycle': (6, 3000), 'freeze': (6, 3000)}.get(case, (8, 1))
    assert reads == [mode, eject, mode]*count
    if case == 'cycle':
        assert gap == 20
        for i in range(count):
            m = 4 if 50 <= i < 2000 else 0
            assert words(header+32+16*i, 4) == (20*i, m, int(i >= 1200), m)
    if case == 'torn':
        assert words(header+32, 4) == (0, 0, 0, 4)


cases = 'context busy create start delete race wait guard back slow torn cycle freeze'
if tone:
    cases = 'context busy create start delete race wait guard back slow torn freeze idle hold short other gap page pending card ok token stale awake wrongtask delerr replug postlost'
for case in cases.split():
    run(case)
    print('PASS', case)

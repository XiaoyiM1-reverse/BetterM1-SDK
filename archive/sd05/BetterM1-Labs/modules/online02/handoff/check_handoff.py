"""Offline-only, fixed RC1 handoff regression. No board or user image input."""
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch

HERE = Path(__file__).resolve().parent
sys.dont_write_bytecode = True
sys.path.insert(0, str(HERE.parent))
import arm_stream
import check_online as online
from unicorn import (Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE,
                     UC_PROT_EXEC, UC_PROT_READ, UC_PROT_WRITE)
from unicorn.arm_const import (UC_CPU_ARM_926, UC_ARM_REG_LR, UC_ARM_REG_PC,
                               UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_SP)

RX, SLOT = 0x015e4000, online.test_image.SLOT
HOST_SP, GUEST_SP = online.test_image.DATA, 0x310000
STOP, REPORT = 0x110000, 0x210000
RW, ROX = UC_PROT_READ | UC_PROT_WRITE, UC_PROT_READ | UC_PROT_EXEC


class Handoff(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.images = online.fixtures()
        with patch.object(arm_stream, 'HERE', HERE):
            arm_stream.build()
        with tempfile.TemporaryDirectory(dir=HERE) as tmp:
            cls.program = online.test_image.build(Path(tmp), cls.images.values())

    def setUp(self):
        self.peer = online.ArmPeer()
        self.link = online.SerialLink(self.peer)
        self.client = online.Client(self.link)
        self.assertEqual(self.client.hello(), b'YL02')
        self.entries = []
        self.events = []

    def word(self, symbol):
        return struct.unpack('<I', self.peer.cpu.mem_read(self.peer.symbols[symbol], 4))[0]

    def cycle(self, name, fault=None):
        expected = {'hello': 42, 'timer': 3}[name]
        pinned = self.images[name]
        self.link.requests.clear()
        self.client.upload(pinned, online.RAM)
        self.assertEqual(self.link.requests.count(online.FINISH), 1)
        if fault == 'partial':
            self.peer.feed(b'YL')
        if fault == 'reply':
            self.link.rx.extend(b'!')
        if fault == 'pending':
            self.peer.cpu.mem_write(self.peer.symbols['pending'], struct.pack('<I', 1))
        parser = self.peer.symbols['parser']
        used = struct.unpack('<H', self.peer.cpu.mem_read(parser + 8, 2))[0]
        if self.link.rx or used or self.word('pending'):
            return 'busy'
        self.events.append('drained')
        active, size = self.word('active'), self.word('published')
        if fault == 'metadata':
            size += 1
        if active not in (0, 1) or size != len(pinned):
            return 'metadata'
        addr = self.peer.symbols['slots'] + active * 4096
        if fault == 'staging':
            self.peer.cpu.mem_write(addr, b'\0')
        snapshot = bytes(self.peer.cpu.mem_read(addr, size))
        if snapshot != pinned:
            return 'staging'
        # Model exclusive ownership: no more stream calls until resume.
        for condition in ('rx_off', 'tx_complete', 'irq_masked', 'dma_idle', 'usb_released'):
            if fault == condition:
                return condition
            self.events.append(condition)

        entry, code = self.program
        cpu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
        cpu.ctl_set_cpu_model(UC_CPU_ARM_926)
        cpu.mem_map(0x100000, 0x11000, ROX)
        cpu.mem_write(0x100000, code)
        cpu.mem_map(HOST_SP - 0x4000, 0x4000, RW)
        cpu.mem_map(HOST_SP, 0x1000, UC_PROT_READ)
        cpu.mem_write(HOST_SP, snapshot)
        cpu.mem_map(REPORT, 0x1000, RW)
        cpu.mem_map(SLOT, 0xe000, RW)
        cpu.mem_write(SLOT, b'\xcc' * 0xe000)
        cpu.hook_add(UC_HOOK_CODE, lambda uc, pc, n, ctx: self.entries.append(pc),
                     begin=RX, end=RX)
        cpu.reg_write(UC_ARM_REG_R0, size)
        cpu.reg_write(UC_ARM_REG_R1, int(fault == 'load'))
        cpu.reg_write(UC_ARM_REG_SP, HOST_SP)
        cpu.reg_write(UC_ARM_REG_LR, STOP)
        cpu.emu_start(entry, STOP, count=5_000_000)
        self.assertEqual(cpu.reg_read(UC_ARM_REG_PC), STOP)
        self.assertEqual(cpu.reg_read(UC_ARM_REG_SP), HOST_SP)
        status = cpu.reg_read(UC_ARM_REG_R0)
        report = struct.unpack('<30I', cpu.mem_read(REPORT, 120))
        plan = struct.unpack('<3I', cpu.mem_read(REPORT + 0x100, 12))
        if status:
            self.assertEqual((status, report[26], plan), (6, 10, (0, 0, 0)))
            return 'load'
        self.assertEqual(report[26:], (0, 2, RX, 2))
        self.assertEqual(plan, (2, RX, RX))
        if fault == 'postload':
            cpu.mem_write(SLOT, b'\0\0\0\0')
        for i, base in enumerate((SLOT, SLOT + 0xa000)):
            _, off, _, _, length, mem, _, _ = struct.unpack_from('<8I', pinned, 52 + i*32)
            if cpu.mem_read(base, mem) != pinned[off:off+length] + bytes(mem-length):
                return 'postload'
        self.events.append('verified')
        cpu.mem_map(RX, 4096, ROX)
        cpu.mem_write(RX, bytes(cpu.mem_read(SLOT, 4096)))
        cpu.mem_map(GUEST_SP - 4096, 4096, RW)
        guard = b'\xa5' * 32
        cpu.mem_write(GUEST_SP - 4096, guard)
        host = cpu.mem_read(HOST_SP - 0x4000, 0x4000)
        cpu.mem_protect(HOST_SP - 0x4000, 0x4000, UC_PROT_READ)
        cpu.reg_write(UC_ARM_REG_SP, GUEST_SP)
        cpu.reg_write(UC_ARM_REG_LR, STOP)
        cpu.emu_start(RX, STOP, count=100_000)
        self.assertEqual(cpu.reg_read(UC_ARM_REG_PC), STOP)
        self.assertEqual(cpu.reg_read(UC_ARM_REG_SP), GUEST_SP)
        self.assertEqual(cpu.reg_read(UC_ARM_REG_R0), expected)
        self.assertEqual(cpu.mem_read(GUEST_SP - 4096, 32), guard)
        self.assertEqual(cpu.mem_read(SLOT + 0xdfe0, 32), b'\xcc' * 32)
        self.assertEqual(cpu.mem_read(HOST_SP - 0x4000, 0x4000), host)
        cpu.mem_protect(HOST_SP - 0x4000, 0x4000, RW)
        cpu.reg_write(UC_ARM_REG_SP, HOST_SP)
        self.events.append('returned')
        self.peer.reset()
        self.assertEqual(self.client.hello(), b'YL02')
        self.assertEqual(self.client.download(online.RAM), pinned)
        self.events.append('resumed')
        return expected

    def test_successive_slots(self):
        for name, value, active in [('hello', 42, 1), ('timer', 3, 0)]:
            self.events.clear()
            self.assertEqual(self.cycle(name), value)
            self.assertEqual(self.word('active'), active)
            self.assertEqual(self.events, ['drained', 'rx_off', 'tx_complete', 'irq_masked',
                                          'dma_idle', 'usb_released', 'verified', 'returned', 'resumed'])
        self.assertEqual(self.entries, [RX, RX])

    def test_ambiguous_commit(self):
        def lose_ack(frame):
            if frame[3] == online.FINISH:
                self.assertEqual(self.peer.feed(frame)[8], 0)
                self.peer.reset()
                raise ConnectionError('lost ACK')

        self.link.fault = lose_ack
        with self.assertRaisesRegex(ConnectionError, 'lost ACK'):
            self.cycle('timer')
        self.assertEqual(self.word('published'), len(self.images['timer']))
        self.assertEqual(self.link.requests.count(online.FINISH), 1)
        self.assertEqual((self.events, self.entries), ([], []))

    def test_fail_closed(self):
        for fault in ('partial', 'reply', 'pending', 'metadata', 'staging', 'rx_off', 'tx_complete',
                      'irq_masked', 'dma_idle', 'usb_released', 'load', 'postload'):
            with self.subTest(fault=fault):
                self.peer.reset()
                self.link.rx.clear()
                self.events.clear()
                expected = 'busy' if fault in ('partial', 'reply', 'pending') else fault
                self.assertEqual(self.cycle('hello', fault), expected)
                self.assertEqual(self.entries, [])
                self.assertNotIn('verified', self.events)


if __name__ == '__main__':
    unittest.main(verbosity=2)

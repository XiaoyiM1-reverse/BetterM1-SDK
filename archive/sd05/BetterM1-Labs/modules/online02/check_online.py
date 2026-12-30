"""Offline Client -> YL v1 -> ARM926 online receiver -> read-back -> ELF loader."""
import hashlib
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from zipfile import ZipFile
import zlib

sys.dont_write_bytecode = True
from arm_stream import ArmPeer, HERE, LOADER, ROOT, SerialLink
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_PROT_EXEC, UC_PROT_READ, UC_PROT_WRITE
from unicorn.arm_const import (UC_CPU_ARM_926, UC_ARM_REG_LR, UC_ARM_REG_PC,
                               UC_ARM_REG_R0, UC_ARM_REG_SP)

sys.path[:0] = [str(ROOT / 'YILink/src'), str(LOADER / 'loader')]
from yilink.transfer import Client, RAM, CHUNK, FINISH, CANCEL, TransferError
import test_image

PINS = {
    'hello': (1164, '8b2d9f3b972e87f8a6d6822254e46431a9757537ac601ed6d7c25fec25df6edb'),
    'timer': (1216, 'fee1cbb17d538e910b35b8ab284f5b79b9361d6c48cc84ebd4a86c158270ae33'),
    'logger': (41148, 'd5afb35898c89fe26417ccd78792ced0b1312dfaf82ce68d59a6c4b791d9829f'),
}


def fixtures():
    archive = LOADER / 'out/YILoader-P1A-0.1-rc1.zip'
    data = {}
    for name, (size, digest) in PINS.items():
        if archive.exists():
            with ZipFile(archive) as z:
                with z.open(f'experiments/{name.upper()}.ELF') as source:
                    blob = source.read(size + 1)
        else:
            folder = LOADER / 'out/p1a-rc/experiments'
            with (folder / ('LOGGER.ELF' if name == 'logger' else name + '.elf')).open('rb') as source:
                blob = source.read(size + 1)
        if len(blob) != size or hashlib.sha256(blob).hexdigest() != digest:
            raise ValueError(f'RC1 fixture mismatch: {name}')
        data[name] = blob
    return data


class Online(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.images = fixtures()
        with tempfile.TemporaryDirectory(dir=HERE) as tmp:
            cls.program = test_image.build(Path(tmp), cls.images.values())

    def load(self, data, expected):
        entry, program = self.program
        cpu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
        cpu.ctl_set_cpu_model(UC_CPU_ARM_926)
        cpu.mem_map(0x100000, 0x120000)
        cpu.mem_write(0x100000, program)
        cpu.mem_write(test_image.DATA, data)
        slot = test_image.SLOT
        cpu.mem_map(slot, 0xe000, UC_PROT_READ | UC_PROT_WRITE)
        cpu.mem_write(slot, b'\xcc' * 0xe000)
        cpu.reg_write(UC_ARM_REG_R0, len(data))

        def invoke(address):
            cpu.reg_write(UC_ARM_REG_SP, test_image.DATA)
            cpu.reg_write(UC_ARM_REG_LR, 0x110000)
            cpu.emu_start(address, 0x110000, count=5_000_000)
            self.assertEqual(cpu.reg_read(UC_ARM_REG_PC), 0x110000)
            self.assertEqual(cpu.reg_read(UC_ARM_REG_SP), test_image.DATA)
            return cpu.reg_read(UC_ARM_REG_R0)

        status = invoke(entry)
        report = struct.unpack('<30I', cpu.mem_read(0x210000, 120))
        if expected is None:
            self.assertEqual((status, report[26]), (5, 10))
            self.assertEqual(cpu.mem_read(slot, 0xe000), b'\xcc' * 0xe000)
            return
        self.assertEqual((status, *report[26:]), (0, 0, 2, 0x015e4000, 2))
        # Snapshot the loader's high alias into the guest's executable low view.
        rx = report[28]
        cpu.mem_map(rx, 0xa000, UC_PROT_READ | UC_PROT_EXEC)
        cpu.mem_write(rx, bytes(cpu.mem_read(slot, 0xa000)))
        self.assertEqual(invoke(rx), expected)
        self.assertEqual(cpu.mem_read(slot + 0xdfe0, 32), b'\xcc' * 32)

    def test_elf(self):
        link = SerialLink(ArmPeer())
        client = Client(link)
        self.assertEqual(client.hello(), b'YL02')
        for name, result in [('hello', 42), ('timer', 3)]:
            image = self.images[name]
            progress = []
            client.upload(image, RAM, lambda n, total: progress.append((n, total)))
            self.assertEqual(progress[-1], (len(image), len(image)))
            data = client.download(RAM)
            self.assertEqual(data, image)
            self.load(data, result)
            self.load(data[:-1] + bytes([data[-1] ^ 1]), None)
            print(f'{name}: {len(data)} B -> {result}; substitution rejected')

    def test_rollback(self):
        peer = ArmPeer()
        link = SerialLink(peer)
        old, new = self.images['hello'], self.images['timer']
        stop = []
        client = Client(link, stopped=lambda: bool(stop))
        client.upload(old, RAM)
        with self.assertRaises(InterruptedError):
            client.upload(new, RAM, lambda n, total: stop.append(n))
        stop.clear()
        self.assertEqual(link.requests[-1], CANCEL)
        self.assertEqual(client.download(RAM), old)

        def mismatch(frame):
            if frame[3] == CHUNK:
                frame[12] ^= 1
                struct.pack_into('<I', frame, len(frame)-4, zlib.crc32(frame[:-4]))
                link.fault = None

        link.fault = mismatch
        with self.assertRaisesRegex(TransferError, '0x23: status 4'):
            client.upload(new, RAM)
        self.assertEqual(client.download(RAM), old)

        def disconnect(frame):
            if frame[3] == CHUNK and struct.unpack_from('<I', frame, 8)[0]:
                self.assertEqual(peer.feed(frame[:10]), b'')
                peer.reset()
                raise ConnectionError('disconnected mid-frame')

        link.fault = disconnect
        with self.assertRaisesRegex(ConnectionError, 'mid-frame'):
            client.upload(new, RAM)
        self.assertEqual(link.requests[-1], CHUNK)
        with self.assertRaises(ConnectionError):
            client.download(RAM)
        self.assertEqual(client.reconnect(SerialLink(peer)), b'YL02')
        recovered = client.download(RAM)
        self.assertEqual(recovered, old)
        self.load(recovered, 42)
        client.upload(new, RAM)
        self.assertEqual(client.download(RAM), new)

    def test_lost_finish_ack(self):
        peer = ArmPeer()
        link = SerialLink(peer)
        client = Client(link)
        client.upload(self.images['hello'], RAM)

        def drop_ack(frame):
            if frame[3] == FINISH:
                reply = peer.feed(frame)
                self.assertEqual(reply[8], 0)
                peer.reset()
                raise ConnectionError('lost ACK')

        link.requests.clear()
        link.fault = drop_ack
        with self.assertRaisesRegex(ConnectionError, 'lost ACK'):
            client.upload(self.images['timer'], RAM)
        self.assertEqual(link.requests.count(FINISH), 1)
        self.assertEqual(link.requests[-1], FINISH)
        client.reconnect(SerialLink(peer))
        self.assertEqual(client.download(RAM), self.images['timer'])


if __name__ == '__main__':
    unittest.main(verbosity=2)

import hashlib
import struct
import unittest
from unittest.mock import patch

import serial

from yilink.protocol import Decoder, encode
from yilink.transfer import MAX_SIZE, RAM, SD, Client, TransferError


class Device:
    """Single outstanding request; fragment both header and payload on read."""

    def __init__(self):
        self.trace = []
        self.rx = b''
        self.images = [b'old RAM', b'old SD']
        self.pending = None
        self.filter = lambda kind, seq, body: encode(kind | 0x80, seq, body)

    def write(self, raw):
        assert not self.rx
        (kind, seq, body), = Decoder().feed(raw)
        self.trace.append((kind, seq, body))
        result = b'\0'
        if kind == 0x20:
            assert not body
            self.pending = None
            result += b'YL02'
        elif kind == 0x21:
            self.dest, self.size, self.digest = struct.unpack('<BI32s', body)
            self.pending = bytearray()
        elif kind == 0x22:
            assert struct.unpack_from('<I', body)[0] == len(self.pending)
            self.pending.extend(body[4:])
        elif kind == 0x23:
            assert not body and len(self.pending) == self.size
            assert hashlib.sha256(self.pending).digest() == self.digest
            self.images[self.dest] = bytes(self.pending)
            self.pending = None
        elif kind == 0x24:
            dest, offset = struct.unpack('<BI', body)
            result += self.images[dest][offset:offset + 124]
        elif kind == 0x25:
            assert not body
            self.pending = None
        else:
            raise AssertionError(kind)
        self.rx = self.filter(kind, seq, result)
        return len(raw)

    def read(self, size):
        assert size > 0
        n = min(7, size)
        block, self.rx = self.rx[:n], self.rx[n:]
        return block


class TransferTests(unittest.TestCase):
    def setUp(self):
        self.port = Device()
        self.client = Client(self.port)

    def commands(self):
        return [k for k, _, _ in self.port.trace]

    def test_roundtrip_and_exact_multiple_eof(self):
        self.assertEqual(self.client.hello(), b'YL02')
        for dest, size in ((SD, 248), (RAM, 125)):
            data = bytes(range(size))
            calls = []
            self.port.trace.clear()
            self.client.upload(data, dest, lambda n, total: calls.append((n, total)))
            self.assertEqual(calls, [(124, size), (size, size)])
            self.assertEqual(self.commands(), [0x21, 0x22, 0x22, 0x23] + [0x24] * (size // 124 + 1))
            self.assertEqual(self.port.images[dest], data)
            self.assertEqual(self.client.download(dest), data)

    def test_bad_input_before_write(self):
        for data, dest in ((b'', RAM), (b'x', 2), (bytes(MAX_SIZE + 1), SD)):
            with self.assertRaises(ValueError):
                self.client.upload(data, dest)
        self.assertFalse(self.port.trace)

    def test_wrong_version_crc_sequence_kind_and_empty_payload(self):
        for reply in (encode(0xa0, 1, b'\0YL01'), encode(0xa0, 1, b'\0YL02')[:-1] + b'!',
                      encode(0xa0, 2, b'\0YL02'), encode(0xa1, 1, b'\0YL02'), encode(0xa0, 1)):
            port = Device()
            port.filter = lambda *_: reply
            with self.assertRaises(ValueError):
                Client(port).upload(b'x', SD)
            self.assertEqual(len(port.trace), 1)

    def test_status_cancels_without_commit(self):
        self.port.filter = lambda k, s, b: encode(k | 128, s, b'\x05' if k == 0x22 else b)
        with self.assertRaisesRegex(TransferError, 'status 5'):
            self.client.upload(b'x', RAM)
        self.assertEqual(self.commands(), [0x20, 0x21, 0x22, 0x25])
        self.assertEqual(self.port.images[RAM], b'old RAM')

    def test_stop_between_chunks(self):
        client = Client(self.port, stopped=lambda: 0x22 in self.commands())
        with self.assertRaises(InterruptedError):
            client.upload(bytes(125), SD)
        self.assertEqual(self.commands(), [0x20, 0x21, 0x22, 0x25])
        self.assertIsNone(self.port.pending)

    def test_bad_readback_is_not_success(self):
        self.port.filter = lambda k, s, b: encode(k | 128, s, b'\0y' if k == 0x24 else b)
        with self.assertRaisesRegex(TransferError, 'read-back'):
            self.client.upload(b'x', SD)
        self.assertEqual(self.commands()[-2:], [0x23, 0x24])

    def test_read_limits(self):
        self.port.filter = lambda k, s, b: encode(k | 128, s, bytes(126) if k == 0x24 else b)
        with self.assertRaises(ValueError):
            self.client.download(SD)
        with patch('yilink.transfer.MAX_SIZE', 3), self.assertRaises(ValueError):
            Client(Device()).download(RAM)

    def test_lost_finish_ack_requires_explicit_reconnect(self):
        self.port.filter = lambda k, s, b: b'' if k == 0x23 else encode(k | 128, s, b)
        client = Client(self.port, timeout=0.05)
        with self.assertRaises(TimeoutError):
            client.upload(b'x', RAM)
        with self.assertRaises(ConnectionError):
            client.upload(b'x', RAM)
        self.assertEqual(self.commands(), [0x20, 0x21, 0x22, 0x23])
        new = Device()
        self.assertEqual(client.reconnect(new), b'YL02')
        self.assertEqual([k for k, *_ in new.trace], [0x20])

    def test_pyserial_loopback_is_not_a_loader(self):
        with serial.serial_for_url('loop://', baudrate=115200) as port:
            client = Client(port, timeout=1)
            self.assertEqual((port.timeout, port.write_timeout), (1, 1))
            with self.assertRaisesRegex(ValueError, 'response type'):
                client.hello()

    def test_max_size_and_sequence_wrap(self):
        self.client._seq = 65534
        image = bytes(range(256)) * (MAX_SIZE // 256)
        self.client.upload(image, SD)
        self.assertEqual(self.port.images[SD], image)
        self.assertEqual([s for _, s, _ in self.port.trace[:3]], [65535, 0, 1])

    def test_short_write_and_disconnect(self):
        with patch.object(self.port, 'write', return_value=1), self.assertRaises(ConnectionError):
            self.client.hello()
        with patch.object(self.port, 'read', side_effect=serial.SerialException('unplugged')):
            with self.assertRaisesRegex(OSError, 'unplugged'):
                self.client.reconnect(self.port)
        self.assertEqual(self.commands(), [0x20])

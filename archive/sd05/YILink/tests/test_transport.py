import unittest
from types import SimpleNamespace
from unittest.mock import Mock, patch

from yilink import transport
from yilink.protocol import Decoder, LOG, encode


DEVICE = SimpleNamespace(device='COM3', vid=0xFFFE, pid=0x0CDC)


class FramingTests(unittest.TestCase):
    def test_dtr_noise_split_magic_and_max_payload(self):
        decoder = Decoder()
        payload = bytes(range(128))
        wire = encode(LOG, 65535, payload)
        self.assertEqual(list(decoder.feed(b'partial stream' + wire[:1])), [])
        self.assertEqual(list(decoder.feed(wire[1:])), [(LOG, 65535, payload)])
        self.assertEqual(decoder.buf, b'')

    def test_bad_version_and_size_rejected_before_body(self):
        for header in (b'YL\x02\x05\x01\0\0\0', b'YL\x01\x05\x01\0\x81\0'):
            with self.assertRaisesRegex(ValueError, 'header'):
                list(Decoder().feed(header))
        with self.assertRaises(ValueError):
            encode(LOG, 1, b'x' * 129)


class ObserveTests(unittest.TestCase):
    def setUp(self):
        self.events = []
        self.now = 0.0
        self.port = Mock()
        self.port.write.side_effect = len
        self.serial = Mock(return_value=self.port)
        self.ports = Mock(return_value=[DEVICE])
        clock = SimpleNamespace(monotonic=lambda: self.now, sleep=self.advance)
        mocks = patch.multiple(transport, Serial=self.serial, comports=self.ports, time=clock)
        mocks.start()
        self.addCleanup(mocks.stop)

    def advance(self, seconds):
        self.now += seconds

    def run_observer(self, stop_at=200):
        transport.observe(self.events.append, lambda: self.now >= stop_at)
        return self.events[-1]

    def test_no_matching_port(self):
        self.ports.return_value = [SimpleNamespace(device='COM5', vid=None, pid=None)]
        event = self.run_observer()
        self.assertEqual(event['event'], 'error')
        self.assertGreaterEqual(event['t_ms'], 60000)
        self.serial.assert_not_called()

    def test_cancel_before_discovery(self):
        self.assertEqual(self.run_observer(stop_at=0)['event'], 'stopped')
        self.serial.assert_not_called()
        self.ports.assert_not_called()

    def test_short_write(self):
        self.port.write.side_effect = lambda data: len(data) - 1
        self.assertEqual(self.run_observer()['message'], 'short HELLO')
        self.port.read.assert_not_called()
        self.port.close.assert_called_once_with()

    def test_read_error_is_not_proof_of_removal(self):
        self.port.read.side_effect = OSError('driver error')
        event = self.run_observer()
        self.assertEqual(event['event'], 'error')
        self.assertFalse(event['return_verified'])
        self.port.close.assert_called_once_with()

    def test_empty_read_then_reenumeration_is_not_same_session(self):
        replacement = SimpleNamespace(device='COM7', vid=DEVICE.vid, pid=DEVICE.pid)
        self.ports.side_effect = [[DEVICE], [replacement]]
        self.port.read.return_value = b''
        event = self.run_observer()
        self.assertEqual(event['event'], 'disconnected')
        self.assertFalse(event['data_complete'])
        self.serial.assert_called_once()

    def test_stop_while_still_present_after_completion(self):
        records = [encode(LOG, n, f'I/LOGGER session=7 seq={n}\n'.encode())
                   for n in range(1, 1001)]
        trailer = encode(LOG, 1001, b'I/LOGGER session=7 done=1000 dropped=0\n')
        self.port.read.side_effect = [encode(0x81, 1, b'LOGGER'), *records, trailer]
        event = self.run_observer(stop_at=0.5)
        self.assertEqual(self.events[-2], dict(event='complete', records=1000, t_ms=0))
        self.assertEqual(event['event'], 'stopped')
        self.assertTrue(event['data_complete'])
        self.assertFalse(event['return_verified'])
        self.assertEqual(event['elapsed_ms'], 500)
        self.port.close.assert_called_once_with()

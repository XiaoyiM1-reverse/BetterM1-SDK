"""RC1 LOGGER wire replay: no device, wall clock or production encoder."""
import struct
import unittest
import zlib
from types import SimpleNamespace
from unittest.mock import Mock, patch

from yilink import transport


def frame(kind, seq, payload=b''):
    body = struct.pack('<2sBBHH', b'YL', 1, kind, seq, len(payload)) + payload
    return body + struct.pack('<I', zlib.crc32(body))


def log(seq, session=1):
    return frame(5, seq, f'I/LOGGER   session={session} seq={seq}\n'.encode())


HELLO = frame(0x81, 1, b'LOGGER')
RECORDS = b''.join(log(i) for i in range(1, 1001))
DONE = frame(5, 1001, b'I/LOGGER   session=1 done=1000 dropped=0\n')


class Replay:
    def __init__(self, data, *, remove=True, short_write=False):
        self.rx = bytearray(data)
        self.now = 0.0
        self.remove = remove
        self.short_write = short_write
        self.dtr = False
        self.close = Mock()
        self.writes = []
        self.devices = [SimpleNamespace(device='COM19', vid=0xfffe, pid=0x0cdc)]

    def monotonic(self):
        return self.now

    def sleep(self, seconds):
        self.now += seconds

    def comports(self):
        unrelated = SimpleNamespace(device='COM2', vid=0xfffe, pid=1)
        if self.remove and self.now >= 8:
            self.devices.clear()
        return [unrelated] if self.now < 0.3 else [unrelated, *self.devices]

    def write(self, data):
        self.writes.append((self.dtr, data))
        return len(data) - 1 if self.short_write else len(data)

    def read(self, size):
        if not self.rx:
            self.sleep(0.1)
            if self.remove:
                self.devices.clear()
                raise OSError('unplugged')
            return b''
        # Split headers and CRCs, then deliver several frames per read.
        size = min(size, 3 if self.rx.startswith(b'YL\x01\x81') else 137)
        self.sleep(0.01)
        chunk = bytes(self.rx[:size])
        del self.rx[:size]
        return chunk


class SessionTests(unittest.TestCase):
    def replay(self, port, stop_at=300):
        events = []
        with (patch.object(transport, 'time', port),
              patch.object(transport, 'comports', port.comports),
              patch.object(transport, 'Serial', return_value=port) as serial):
            transport.observe(events.append, lambda: port.now >= stop_at)
        if port.writes:
            serial.assert_called_once_with('COM19', 115200, timeout=0.1, write_timeout=1)
            self.assertEqual(port.writes, [(True, frame(1, 1))])
            port.close.assert_called_once_with()
        else:
            serial.assert_not_called()
        return events

    def test_complete_then_removed_is_not_verified_return(self):
        events = self.replay(Replay(HELLO + RECORDS + DONE))
        names = [e['event'] for e in events]
        self.assertEqual([n for n in names if n != 'log'],
                         ['ready', 'connected', 'hello', 'complete', 'disconnected'])
        self.assertEqual([e['seq'] for e in events if e['event'] == 'log'],
                         list(range(1, 1002)))
        times = [e['t_ms'] for e in events]
        self.assertEqual(times, sorted(times))
        self.assertLess(times[-2], 8000)
        self.assertGreaterEqual(times[-1], 8000)
        self.assertAlmostEqual(events[-1]['elapsed_ms'], times[-1] - times[1], delta=1)
        self.assertIs(events[-1]['data_complete'], True)
        self.assertIs(events[-1]['return_verified'], False)

    def test_missing_summary_is_incomplete_even_after_1000_records(self):
        events = self.replay(Replay(HELLO + RECORDS))
        self.assertNotIn('complete', [e['event'] for e in events])
        self.assertEqual(events[-1]['event'], 'disconnected')
        self.assertIs(events[-1]['data_complete'], False)
        self.assertIs(events[-1]['return_verified'], False)

    def test_invalid_streams_fail_before_removal(self):
        for case, data in {
            'identity': frame(0x81, 1, b'MON-01'),
            'wrong reply sequence': frame(0x81, 2, b'LOGGER'),
            'crc': HELLO[:-1] + bytes([HELLO[-1] ^ 1]),
            'gap': HELLO + log(1) + log(3),
            'duplicate': HELLO + log(1) * 2,
            'session change': HELLO + log(1) + log(2, session=2),
            'text mismatch': HELLO + frame(5, 1, b'I/LOGGER   session=1 seq=2\n'),
            'dropped': HELLO + RECORDS + frame(5, 1001, b'I/LOGGER   session=1 done=1000 dropped=1\n'),
        }.items():
            with self.subTest(case=case):
                events = self.replay(Replay(data))
                self.assertNotIn('complete', [e['event'] for e in events])
                self.assertEqual(events[-1]['event'], 'error')
                self.assertTrue(events[-1]['message'])

    def test_ambiguous_devices_never_open(self):
        port = Replay(b'')
        port.devices.append(SimpleNamespace(device='COM22', vid=0xfffe, pid=0x0cdc))
        self.assertEqual(self.replay(port)[-1]['event'], 'error')
        self.assertFalse(port.writes)

    def test_unrelated_port_ignored_while_waiting(self):
        port = Replay(b'')
        port.devices.clear()
        self.assertEqual(self.replay(port, stop_at=1)[-1]['event'], 'stopped')
        self.assertFalse(port.writes)

    def test_short_hello_write_fails_before_capture(self):
        port = Replay(HELLO, short_write=True)
        self.assertEqual(self.replay(port)[-1]['event'], 'error')
        self.assertTrue(port.writes)
        self.assertEqual(port.rx, HELLO)

    def test_silent_device_times_out(self):
        port = Replay(b'', remove=False)
        end = self.replay(port)[-1]
        self.assertEqual(end['event'], 'error')
        self.assertAlmostEqual(end['elapsed_ms'], 115_000, delta=100)
        self.assertTrue(port.writes)

    def test_wait_timeout_never_opens_an_unrelated_port(self):
        port = Replay(b'')
        port.devices.clear()
        end = self.replay(port)[-1]
        self.assertEqual(end['event'], 'error')
        self.assertAlmostEqual(end['t_ms'], 60_000, delta=100)
        self.assertFalse(port.writes)

    def test_stop_after_summary_is_not_disconnect(self):
        port = Replay(HELLO + RECORDS + DONE, remove=False)
        end = self.replay(port, stop_at=6)[-1]
        self.assertEqual(end['event'], 'stopped')
        self.assertIs(end['data_complete'], True)
        self.assertIs(end['return_verified'], False)

    def test_stop_during_capture_closes_port(self):
        events = self.replay(Replay(HELLO, remove=False), stop_at=1)
        self.assertIn('hello', [e['event'] for e in events])
        self.assertEqual(events[-1]['event'], 'stopped')

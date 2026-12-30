import struct
import unittest
from unittest.mock import patch

from yilink import debug_client as dbg
from yilink.protocol import Decoder, encode


def status(state=2, hit=0, session=20, build=10):
    return struct.pack('<B4sIIIBiIIII', 0, b'DBG2', build, session, hit, state,
                       -2, 100, 47, 0xffffffff, 1234)


class FakePort:
    def __init__(self, clock, *responses):
        self.clock = clock
        self.responses = iter(responses)
        self.requests = []
        self.pending = bytearray()
        self.is_open = True
        self.dtr = False

    def write(self, request):
        (frame,) = Decoder().feed(request)
        self.requests.append(frame)
        kind, seq, _ = frame
        reply = next(self.responses)
        if reply is None:
            return len(request)
        if callable(reply):
            return reply(request)
        self.pending.extend(encode(kind | 0x80, seq, reply))
        return len(request)

    def read(self, size):
        self.clock.now += .001
        size = min(5, size)
        chunk = bytes(self.pending[:size])
        del self.pending[:size]
        return chunk

    def close(self):
        self.is_open = False


class DebugClientTests(unittest.TestCase):
    def setUp(self):
        self.now = 0.0
        self.enterContext(patch.object(dbg.time, 'monotonic', lambda: self.now))
        self.serial = self.enterContext(patch.object(dbg, 'Serial'))
        self.client = dbg.DebugClient('COM7', timeout=.1)
        self.addCleanup(self.client.close)

    def test_long_connection_and_commands(self):
        port = FakePort(self, status(), status(1), status(hit=1), status(1, 1),
                        status(3, 1), status(5, 1))
        self.serial.return_value = port
        client = self.client
        self.assertEqual(client.connect(), dbg.DebugStatus(10, 20, 0, 2, -2, 100, 47,
                                                          0xffffffff, 1234))
        self.assertTrue(port.dtr)
        self.assertTrue(client.can_act)
        self.assertTrue(client.can_finish)
        self.assertAlmostEqual(client.elapsed_ms, 11)
        self.assertEqual(client.step().state, 1)
        self.assertFalse(client.can_finish)
        for action in (client.step, client.resume, client.finish):
            with self.assertRaises(dbg.DebugError):
                action()
        client.query()
        client.resume()
        client.query()
        self.assertFalse(client.can_act)
        self.assertTrue(client.can_finish)
        self.assertEqual(client.finish().state, 5)
        self.assertFalse(client.can_finish)
        self.serial.assert_called_once_with('COM7', 115200, timeout=.02, write_timeout=.1)
        first = struct.pack('<III', 10, 20, 0)
        second = struct.pack('<III', 10, 20, 1)
        self.assertEqual(port.requests, [(0x30, 1, b''), (0x32, 2, first), (0x30, 3, b''),
                                         (0x31, 4, second), (0x30, 5, b''), (0x33, 6, second)])
        client.close()
        client.close()
        self.assertFalse(port.is_open)

    def test_timeout_after_action_never_replays(self):
        first = FakePort(self, status(), None)
        second = FakePort(self, status(1))
        self.serial.side_effect = [first, second]
        client = self.client
        client.connect()
        with self.assertRaisesRegex(dbg.DebugError, 'timed out'):
            client.resume()
        self.assertGreaterEqual(client.elapsed_ms, 100)
        self.assertFalse(first.is_open)
        for action in (client.step, client.query, client.resume, client.finish):
            with self.assertRaisesRegex(dbg.DebugError, 'reconnect'):
                action()
        self.assertEqual(client.reconnect().state, 1)
        self.assertEqual(len(first.requests), 2)
        self.assertEqual(second.requests, [(0x30, 3, b'')])

    def test_consumed_hit_remains_spent_after_reconnect(self):
        first = FakePort(self, status(), status(1))
        second = FakePort(self, status(), status(session=21), status(5, session=21))
        self.serial.side_effect = [first, second]
        client = self.client
        client.connect()
        client.resume()
        client.reconnect()
        self.assertFalse(first.is_open)
        self.assertFalse(client.can_act)
        self.assertFalse(client.can_finish)
        client.query()
        self.assertTrue(client.can_act)
        client.finish()
        self.assertEqual(second.requests[-1], (0x33, 5, struct.pack('<III', 10, 21, 0)))

    def test_hit_rollback_across_reconnect_requires_new_query(self):
        first = FakePort(self, status(hit=11))
        second = FakePort(self, status(hit=10))
        third = FakePort(self, status(hit=1, session=21))
        self.serial.side_effect = [first, second, third]
        self.client.connect()
        with self.assertRaisesRegex(dbg.DebugError, 'stale'):
            self.client.reconnect()
        self.assertFalse(second.is_open)
        self.assertFalse(self.client.can_act)
        self.assertEqual(self.client.reconnect().session, 21)
        self.assertTrue(self.client.can_act)

    def test_fault_and_exit_are_observation_only(self):
        self.serial.return_value = FakePort(self, status(4), status(5))
        self.assertEqual(self.client.connect().state, 4)
        self.assertFalse(self.client.can_act)
        self.assertFalse(self.client.can_finish)
        self.assertEqual(self.client.query().state, 5)
        self.assertFalse(self.client.can_act)
        self.assertFalse(self.client.can_finish)

    def test_action_ack_must_match_identity(self):
        for ack in (status(1, build=11), status(1, session=21), status(1, hit=2)):
            self.serial.return_value = FakePort(self, status(), ack)
            self.client.connect()
            with self.assertRaisesRegex(dbg.DebugError, 'identity'):
                self.client.step()
            self.assertFalse(self.client.connected)

    def test_corrupt_or_stale_replies_close_port(self):
        valid = encode(0xb0, 1, status())
        for wire, reason in ((valid[:-1] + bytes([valid[-1] ^ 1]), 'CRC'),
                             (encode(0xb0, 0, status()), 'sequence'),
                             (encode(0xb1, 1, status()), 'type')):
            port = FakePort(self, None)
            port.pending.extend(wire)
            self.serial.return_value = port
            with self.assertRaisesRegex(dbg.DebugError, reason):
                dbg.DebugClient('COM7').connect()
            self.assertFalse(port.is_open)

    def test_invalid_status_and_short_write(self):
        for reply, reason in ((b'', 'missing'), (b'\x07', 'status 7'), (status(6), 'state'),
                              (status()[:-1], 'length'), (status() + b'*', 'length'),
                              (status().replace(b'DBG2', b'YL02'), 'identity'),
                              (lambda request: len(request) - 1, 'short')):
            self.serial.return_value = FakePort(self, reply)
            with self.assertRaisesRegex(dbg.DebugError, reason):
                self.client.connect()
            self.assertFalse(self.client.connected)

    def test_driver_error_and_timeout_configuration(self):
        for timeout in (0, -1, float('inf'), float('nan')):
            with self.assertRaises(ValueError):
                dbg.DebugClient('COM7', timeout=timeout)
        self.serial.side_effect = OSError('busy')
        with self.assertRaisesRegex(dbg.DebugError, 'busy'):
            self.client.connect()
        self.assertFalse(self.client.connected)

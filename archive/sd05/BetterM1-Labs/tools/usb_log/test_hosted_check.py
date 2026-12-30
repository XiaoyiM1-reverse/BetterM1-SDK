"""Offline hosted CDC tests; no pyserial dependency."""
import contextlib
import io
import json
from types import SimpleNamespace
import unittest
from unittest.mock import Mock, patch

import hosted_check as hc


def device(name='COM4', vid=0xfffe, serial='test'):
    return SimpleNamespace(device=name, vid=vid, pid=0x0cdc,
                           serial_number=serial, location='1-2')


class Echo:
    def __init__(self, **kwargs):
        self.is_open = False
        self.data = b''
        self.writes = []

    def open(self):
        self.initial = self.port, self.dtr, self.rts
        self.is_open = True

    def write(self, payload):
        self.writes.append((len(payload), self.dtr))
        self.data = payload
        return len(payload)

    def read(self, size):
        n = min(size, 64)
        data, self.data = self.data[:n], self.data[n:]
        return data

    def close(self):
        self.final_dtr = self.dtr
        self.is_open = False


class HostedTest(unittest.TestCase):
    def probe(self, expected, *, length=None, wait=False, ports=None, factory=Echo):
        self.opened = []

        def create(**kwargs):
            self.assertIsNone(kwargs['port'])
            self.opened.append(factory(**kwargs))
            return self.opened[-1]

        args = SimpleNamespace(port=None if wait else 'COM4', wait_new=wait, length=length)
        trace = io.StringIO()
        with patch.object(hc.time, 'sleep'), contextlib.redirect_stderr(io.StringIO()), \
                contextlib.redirect_stdout(io.StringIO()):
            result = hc.run(args, trace, create, ports or (lambda: [device()]))
        self.rows = [json.loads(line) for line in trace.getvalue().splitlines()]
        self.assertEqual(result, expected, self.rows[-1])
        self.assertEqual(self.rows[-1]['event'], 'fail' if expected else 'pass')
        self.assertTrue(all(not p.is_open for p in self.opened))

    def test_full(self):
        self.probe(0)
        expected = [1025, 1024, 1023, 513, 512, 511, 257, 256, 255, 129, 128, 127, 65, 64, 63, 1]
        self.assertEqual(len(self.opened), 2)
        for port, sizes in zip(self.opened, (expected, [1025])):
            self.assertEqual(port.initial, ('COM4', False, False))
            self.assertEqual(port.writes, [(size, True) for size in sizes])
            self.assertFalse(port.final_dtr)
        self.assertEqual(sum(r['event'] == 'echo_ok' for r in self.rows), 17)

    def test_wait_single(self):
        first = [True]
        self.probe(0, wait=True, length=65, ports=lambda: [] if first and first.pop() else [device()])
        self.assertEqual(len(self.opened), 1)
        self.assertEqual(self.opened[0].writes, [(65, True)])
        self.assertEqual([r['count'] for r in self.rows if r['event'] == 'read'], [0, 64, 1, 0])

    def test_selection(self):
        for entries in ([], [device('COM5')], [device(vid=1)], [device(), device()]):
            self.probe(1, ports=lambda: entries)
            self.assertFalse(self.opened)
        self.probe(1, wait=True)
        self.assertFalse(self.opened)
        self.probe(1, wait=True, ports=Mock(side_effect=[[], [device(), device('COM5')]]))
        self.assertFalse(self.opened)

    def test_removed_after_open(self):
        self.probe(1, ports=Mock(side_effect=[[device()], [device()], []]))
        self.assertEqual(self.opened[0].writes, [])
        self.assertNotIn('set_dtr', [r['event'] for r in self.rows])

    def test_replaced_before_reopen(self):
        self.probe(1, ports=Mock(side_effect=[[device()]] * 6 + [[device(serial='other')]]))
        self.assertEqual(len(self.opened[0].writes), 16)
        self.assertFalse(any(r['session'] == 2 and r['event'] == 'open' for r in self.rows))
        self.assertIn('changed', self.rows[-1]['detail'])

    def test_bad_first_echo_stops(self):
        class Broken(Echo):
            def write(self, payload):
                super().write(payload)
                self.data = bytes([payload[0] ^ 1]) + payload[1:]
                return len(payload)

        self.probe(1, factory=Broken)
        self.assertEqual(len(self.opened), 1)
        self.assertEqual(self.opened[0].writes, [(1025, True)])
        self.assertEqual(self.rows[-1]['length'], 1025)
        self.assertIn('byte 0', self.rows[-1]['detail'])

    def test_cli_guards_before_discovery(self):
        serial = Mock()
        modules = {'serial': serial, 'serial.tools': serial.tools,
                   'serial.tools.list_ports': serial.tools.list_ports}
        with patch.dict('sys.modules', modules), contextlib.redirect_stderr(io.StringIO()), \
                patch('builtins.open', side_effect=FileExistsError) as create:
            args = ['--trace', 'unused', '--port', 'COM4']
            for extra in ([], ['--exec'], ['--execute', '--length', '0'],
                          ['--execute', '--length', '1026']):
                with self.assertRaises(SystemExit):
                    hc.main(args + extra)
            create.assert_not_called()
            with self.assertRaises(SystemExit):
                hc.main(args + ['--execute'])
            create.assert_called_once_with('unused', 'x', encoding='utf-8')
            serial.tools.list_ports.comports.assert_not_called()
            serial.Serial.assert_not_called()


if __name__ == '__main__':
    unittest.main()

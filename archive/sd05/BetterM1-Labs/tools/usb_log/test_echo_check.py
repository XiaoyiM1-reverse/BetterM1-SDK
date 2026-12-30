import unittest

from echo_check import check_echo


class Port:
    def __init__(self, reply, written=None):
        self.reply = reply
        self.written = written

    def write(self, payload):
        self.observed = payload
        return len(payload) if self.written is None else self.written

    def read(self, size):
        size = min(size, 2)
        data, self.reply = self.reply[:size], self.reply[size:]
        return data


class EchoTest(unittest.TestCase):
    def test_binary_fragmented(self):
        payload = b'\x00\xff\r\n\x00'
        port = Port(payload)
        check_echo(port, payload, 1)
        self.assertEqual(port.observed, payload)

    def test_mismatch(self):
        with self.assertRaisesRegex(ValueError, 'byte 1'):
            check_echo(Port(b'ax'), b'ab', 1)

    def test_extra(self):
        with self.assertRaisesRegex(ValueError, 'extra byte'):
            check_echo(Port(b'abx'), b'ab', 1)

    def test_short_write(self):
        with self.assertRaisesRegex(ValueError, 'short write'):
            check_echo(Port(b'', written=1), b'ab', 1)

    def test_timeout(self):
        with self.assertRaises(TimeoutError):
            check_echo(Port(b''), b'ab', 0)


if __name__ == '__main__':
    unittest.main()

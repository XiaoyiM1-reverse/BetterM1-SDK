"""Host-only synthetic report tests; these do not execute the ARM program."""
import struct
import unittest
import zlib

from decode_mem_l1r import decode


def packed(w):
    w[-1] = -sum(w[:-1]) & 0xffffffff
    return struct.pack('<96I', *w)


def sample(seconds):
    last = seconds // 10
    w = [0] * 96
    w[:10] = [0x524c4d59, 1, 0x415e4000, 65536, 4096, 0, last, 0xffffffff,
              0xc0001000, 0x415de420]
    w[10:14] = [w[8], 96, 0, (last+1)*16]
    w[18:23] = [last+1, 0, 0x13, 0x13, 106528]
    seed = 0x4d314c31
    for page in range(16):
        buf = bytearray()
        for i in range(1024):
            seed = (1664525 * seed + 1013904223) % (1 << 32)
            if not page and not i:
                w[14] = seed
            buf.extend(seed.to_bytes(4, 'little'))
        w[24+page] = w[40+page] = zlib.crc32(buf)
    w[15] = seed
    w[56:61] = [w[9]-56, seconds*1000, 10000, last, seconds*1000]
    w[61:62+last] = range(0, seconds*1000+1, 10000)
    w[92:94] = [0x53494d31, 16384]
    return w


class TestReport(unittest.TestCase):
    def test_profiles(self):
        for seconds in (60, 300):
            w = sample(seconds)
            report = decode(packed(w))
            self.assertTrue(report['passed'])
            self.assertEqual(report['timestamps_ms'][-1], seconds*1000)
            for indices in ((24, 40), (9,), (10,), (60,), (62,), (93,), (18,)):
                changed = w.copy()
                for i in indices:
                    changed[i] ^= 1
                self.assertFalse(decode(packed(changed))['passed'], indices)

    def test_structure(self):
        w = sample(60)
        raw = packed(w)
        with self.assertRaises(ValueError):
            decode(raw[:-1])
        with self.assertRaises(ValueError):
            decode(raw[:-1] + bytes([raw[-1] ^ 1]))
        for i in (0, 2, 22, 57, 58, 92, 94):
            changed = w.copy()
            changed[i] ^= 1
            with self.assertRaises(ValueError):
                decode(packed(changed))

    def test_clock_failure(self):
        for response, flag in ((60001, 32), (0xffffffff, 128)):
            w = sample(60)
            w[5], w[6], w[13], w[18], w[60], w[67] = flag, 5, 96, 6, response, 0
            result = decode(packed(w))
            self.assertFalse(result['passed'])
            self.assertEqual(result['timestamps_ms'][-1], 50000)


if __name__ == '__main__':
    unittest.main()

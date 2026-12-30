import struct
import unittest
import zlib
from yilink.inspector import decode_snapshot


def sample():
    w = [0]*96
    w[:5] = [0x524c4d59,1,0x415e4000,65536,4096]
    w[6:12] = [6,0xffffffff,0x10000,0x415de420,0x10000,128]
    w[13],w[18],w[20],w[21],w[22],w[56] = 112,7,19,19,106528,0x415de3a0
    w[57:61] = [60000,10000,6,60000]
    w[61:68] = range(0,60001,10000)
    w[92:94] = [0x53494d31,16384]
    value = 0x4d314c31
    for page in range(16):
        buf = bytearray()
        for _ in range(1024):
            value = (1664525*value+1013904223)%2**32
            buf.extend(value.to_bytes(4,'little'))
        w[24+page] = w[40+page] = zlib.crc32(buf)
        if not page:
            w[14] = int.from_bytes(buf[:4],'little')
    w[15] = value
    return w


def pack(w):
    return struct.pack('<96I',*w[:95],-sum(w[:95])%2**32)


class MemReports(unittest.TestCase):
    def test_good(self):
        self.assertIn('报告复核通过',decode_snapshot(pack(sample())).render())

    def test_incomplete(self):
        for idx in (5,13,18,24,40,60,65,93):
            w = sample()
            w[idx] = w[idx]-1 if idx == 13 else w[idx]^1
            self.assertIn('异常或未完成',decode_snapshot(pack(w)).render())

    def test_invalid(self):
        for idx in (0,2,3,4,57,92):
            w = sample()
            w[idx] ^= 1
            with self.assertRaises(ValueError):
                decode_snapshot(pack(w))

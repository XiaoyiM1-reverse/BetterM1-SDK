"""Run the pinned ELF fixtures through the actual frame and FAT32 layers."""
import ctypes as c
import sys
from pathlib import Path
from check_online import Online, Client
from yilink.transfer import SD


class Wire:
    def __init__(self, lib):
        self.pending = bytearray()
        self.send = lib.yl_stream_byte
        self.send.argtypes = [c.c_uint8, c.POINTER(c.c_uint8)]
        self.send.restype = c.c_size_t

    def write(self, data):
        buf = (c.c_uint8 * 140)()
        for byte in data:
            self.pending.extend(buf[:self.send(byte, buf)])
        return len(data)

    def read(self, n):
        n = min(n, 17)
        data = bytes(self.pending[:n])
        del self.pending[:n]
        return data


def main(path):
    lib = c.CDLL(str(Path(path).resolve()))
    Online.setUpClass()
    check = Online('test_elf')
    check.assertEqual(lib.mount02(1), 0)
    for name, result in [('hello', 42), ('timer', 3), ('logger', None)]:
        client = Client(Wire(lib))
        client.hello()
        client.upload(check.images[name], SD)
        check.assertEqual(lib.unmount02(0), 0)
        check.assertEqual(lib.mount02(0), 0)
        client = Client(Wire(lib))
        client.hello()
        data = client.download(SD)
        check.assertEqual(data, check.images[name])
        if result is not None:
            check.load(data, result)
        print(name, len(data), 'remount OK', result)
    check.assertEqual(lib.unmount02(1), 0)


if __name__ == '__main__':
    main(sys.argv[1])

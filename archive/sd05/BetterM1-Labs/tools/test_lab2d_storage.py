"""Synthetic regular-file binding tests. No cards; no mount required."""
from pathlib import Path
import struct
import tempfile
import unittest

if __package__:
    from .bind_lab2d_storage import bind, create
else:
    from bind_lab2d_storage import bind, create


def fixture(directory):
    marker=create(directory)
    image=directory/'volume.img'
    size=32+2*520+65536*4
    boot=bytearray(512)
    boot[0]=0xeb
    struct.pack_into('<HBHB',boot,11,512,4,32,2)
    struct.pack_into('<II',boot,32,size,520)
    struct.pack_into('<I',boot,44,2)
    boot[510:]=b'\x55\xaa'
    fat=struct.pack('<4I',0xffffff8,0xfffffff,0xfffffff,0xfffffff)
    root=bytearray(512)
    root[:11]=b'LCDBIND BIN'
    struct.pack_into('<HI',root,26,3,2048)
    with image.open('xb') as f:
        f.write(boot)
        for at,data in ((32,fat),(552,fat),(1072,root),(1076,marker.read_bytes())):
            f.seek(at*512)
            f.write(data)
        f.truncate(size*512)
    return image,marker


class Binding(unittest.TestCase):
    def test_guards(self):
        with tempfile.TemporaryDirectory() as d:
            out=Path(d)
            image,marker=fixture(out)
            meta=bind(image,marker,out)
            self.assertEqual((meta['first'],meta['guards']),(1076,6))
            with self.assertRaises(FileExistsError): create(out)
            for sector,offset in [(0,16),(552,12),(1072,0),(1072,26),(1076,0),(1077,20),(1078,0),(1079,0)]:
                with self.subTest(sector=sector,offset=offset), image.open('r+b') as f:
                    pos=sector*512+offset
                    f.seek(pos)
                    old=f.read(1)
                    f.seek(pos)
                    f.write(bytes([old[0]^1]))
                    f.flush()
                    with self.assertRaises(ValueError): bind(image,marker,out)
                    f.seek(pos)
                    f.write(old)


if __name__=='__main__':
    unittest.main()

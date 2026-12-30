import os
from pathlib import Path
import struct
import tempfile
import unittest
from zipfile import ZipFile

os.environ.setdefault('QT_QPA_PLATFORM', 'offscreen')
from PySide6.QtWidgets import QApplication
from yilink.images import ImagePanel, RC1, parse_elf


def fixture(symbols=False, host=False, rx_size=8, rw_size=12):
    entry = 0x015DA020 if host else 0x015E4000
    count = 3 if host else 2
    b = bytearray(52 + count*32)
    struct.pack_into('<16sHHIIIIIHHHHHH', b, 0, b'\x7fELF\1\1\1', 2, 40, 1,
                     entry, 52, 0, 0x5000200, 52, 32, count, 40, 0, 0)

    def segment(i, va, pa, files, mem, flags):
        struct.pack_into('<8I', b, 52+i*32, 1, len(b), va, pa, files, mem, flags, 4)
        b.extend(bytes(files))

    if host:
        segment(0, entry, entry, 32, 32, 7)
        segment(1, 0x415DA040, 0x015DA040, 32, 32, 6)
        segment(2, 0x415E3FE0, 0x015E3FE0, 65600, 65600, 4)
    else:
        segment(0, entry, entry, rx_size, rx_size, 5)
        segment(1, 0x415EE000, 0x415EE000, 4, rw_size, 6)
    if symbols:
        offset = len(b)
        b.extend(bytes(16) + struct.pack('<IIIBBH', 1, entry, 4, 18, 0, 0xfff1))
        b.extend(b'\0foo\0\0\0\0')
        struct.pack_into('<I', b, 32, len(b))
        struct.pack_into('<H', b, 48, 3)
        b.extend(bytes(40))
        b.extend(struct.pack('<10I', 0, 2, 0, 0, offset, 32, 2, 1, 4, 16))
        b.extend(struct.pack('<10I', 0, 3, 0, 0, offset+32, 8, 0, 0, 1, 0))
    return bytes(b)


class ImageTests(unittest.TestCase):
    def test_lookup(self):
        image = parse_elf(fixture(symbols=True))
        self.assertIn('未匹配', image.summary())
        self.assertIn('0x015E4000', image.lookup('FO'))
        self.assertIn('foo+0x3', image.lookup('0x015e4003'))
        self.assertNotIn('foo', image.lookup('0x015e4004'))
        self.assertIn('文件偏移 0x74', image.lookup('0x015e4000'))
        self.assertIn('补零区', image.lookup('0x415ee004'))
        self.assertIn('未命中', image.lookup('0x415ee00c'))

    def test_limits(self):
        self.assertIn('无可用符号', parse_elf(fixture(rx_size=40960, rw_size=16352)).summary())
        for bad in (fixture(rx_size=40964), fixture(rw_size=16353), fixture(rw_size=3),
                    b'bad', fixture()[:-1], fixture(symbols=True)[:-1]):
            with self.assertRaises(ValueError):
                parse_elf(bad)

    def test_bad_layout(self):
        for field, value in ((18, 3), (24, 0), (44, 1), (52, 0), (56, 52), (64, 0),
                             (72, 20), (76, 7), (80, 3), (88, 116), (92, 0), (108, 5)):
            with self.subTest(field=field), self.assertRaises(ValueError):
                bad = bytearray(fixture())
                struct.pack_into('<I', bad, field, value)
                parse_elf(bytes(bad))

    def test_loader(self):
        blob = fixture(host=True)
        self.assertIn('宿主', parse_elf(blob).summary())
        with self.assertRaises(ValueError):
            parse_elf(blob[:-1]+b'\1')

    def test_panel_clears_old_image(self):
        app = QApplication.instance() or QApplication([])
        panel = ImagePanel()
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)/'example.elf'
            path.write_bytes(fixture(symbols=True))
            panel.load_file(path)
            panel.query.setText('foo')
            panel.query.returnPressed.emit()
            self.assertIn('foo', panel.results.toPlainText())
            panel.load_file(Path(tmp)/'missing')
            self.assertIsNone(panel.image)
            self.assertFalse(panel.results.toPlainText())
            self.assertIn('失败', panel.report.toPlainText())
        panel.close()
        app.processEvents()

    def test_local_release_if_present(self):
        archive = Path(__file__).resolve().parents[2]/'YILoader/out/YILoader-P1A-0.1-rc1.zip'
        if not archive.is_file():
            self.skipTest('未提供可选 RC1 发布包')
        with ZipFile(archive) as z:
            for name in RC1.values():
                folder = 'loader' if name == 'YILoader.elf' else 'experiments'
                image = parse_elf(z.read(f'{folder}/{name}'))
                self.assertEqual(RC1.get(image.digest), name)
                if name == 'LOGGER.ELF':
                    self.assertFalse(image.symbols)
                    self.assertIn('936 / 40960', image.summary())
                    self.assertIn('8500 / 16352', image.summary())
                if name == 'HELLO.ELF':
                    self.assertIn('_start', image.lookup('0x015E4000'))


if __name__ == '__main__':
    unittest.main()

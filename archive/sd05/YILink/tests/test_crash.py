import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest
from zlib import crc32

os.environ.setdefault('QT_QPA_PLATFORM', 'offscreen')
from PySide6.QtWidgets import QApplication
from yilink.crash import CrashPanel, decode_crash, locate_crash
from yilink.images import parse_elf


# Same bytes as the SDK's ARM926 test_crash.c fixture.
VECTOR = bytes.fromhex('424d435201005000000102030405060708090a0b0c0d0e0f1011121314151617'
                       '18191a1b1c1d1e1f7b0000000300000000405e0104405e0100405f41d3000000'
                       '05000000efbeadde000000009042588c')


def patch(offset, value):
    blob = bytearray(VECTOR)
    blob[offset:offset+len(value)] = value
    blob[-4:] = crc32(blob[4:-4]).to_bytes(4, 'little')
    return bytes(blob)


class CrashTests(unittest.TestCase):
    def test_sdk_vector(self):
        record = decode_crash(VECTOR)
        self.assertEqual(record.build_id, bytes(range(32)).hex())
        self.assertEqual((record.session_id, record.kind, record.pc, record.lr, record.sp,
                          record.cpsr, record.fsr, record.far),
                         (123, 3, 0x15e4000, 0x15e4004, 0x415f4000, 0xd3, 5, 0xdeadbeef))
        with self.assertRaisesRegex(ValueError, 'Session ID'):
            locate_crash(record, 124, b'', b'')

    def test_invalid(self):
        for blob in (VECTOR[:-1], VECTOR+b'0', VECTOR[:-1]+b'0', patch(0, b'\1'),
                     patch(4, b'\2'), patch(6, b'\0'), patch(44, b'\4'), patch(72, b'\1')):
            with self.assertRaises(ValueError):
                decode_crash(blob)

    def test_panel(self):
        app = QApplication.instance() or QApplication([])
        panel = CrashPanel()
        self.assertLess(panel.minimumSizeHint().width(), 480)
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)/'fault.bin'
            path.write_bytes(VECTOR)
            panel.paths[0].setText(str(path))
            panel.analyze()
            self.assertIn('Data Abort', panel.results.toPlainText())
            self.assertIn('未定位', panel.results.toPlainText())
            panel.session.setText('123')
            self.assertEqual(panel.results.toPlainText(), '')
        panel.close()
        app.processEvents()

    @unittest.skipUnless(shutil.which('arm-none-eabi-gcc') and shutil.which('arm-none-eabi-objcopy'),
                         'ARM GNU tools required for DWARF integration')
    def test_dwarf(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root/'fault.c').write_text('volatile int x = 1;\nvoid start(void) {\n x++;\n}\n')
            (root/'fault.ld').write_text('ENTRY(start)\nPHDRS { rx PT_LOAD FLAGS(5); rw PT_LOAD FLAGS(6); }\n'
                                         'SECTIONS { .text 0x015e4000 : { *(.text*) } :rx\n'
                                         ' .data 0x415ee000 : { *(.data*) } :rw }\n')
            for version in (4, 5):
                subprocess.run(['arm-none-eabi-gcc', '-mcpu=arm926ej-s', '-marm', '-O0',
                                f'-gdwarf-{version}', '-nostdlib', '-T', 'fault.ld', 'fault.c',
                                '-o', 'debug.elf'], cwd=root, check=True)
                subprocess.run(['arm-none-eabi-objcopy', '--strip-all', 'debug.elf', 'app.elf'],
                               cwd=root, check=True)
                deployed = (root/'app.elf').read_bytes()
                debug = (root/'debug.elf').read_bytes()
                image = parse_elf(deployed)
                record = decode_crash(patch(8, bytes.fromhex(image.digest)))
                self.assertTrue(locate_crash(record, 123, deployed, debug).endswith('fault.c:2'))
                with self.assertRaisesRegex(ValueError, 'Build ID'):
                    locate_crash(record, 123, debug, debug)
                with self.assertRaisesRegex(ValueError, 'DWARF'):
                    locate_crash(record, 123, deployed, deployed)
                for seg in parse_elf(debug).segments:
                    changed = bytearray(debug)
                    changed[seg.offset] ^= 1
                    with self.assertRaisesRegex(ValueError, 'PT_LOAD'):
                        locate_crash(record, 123, deployed, bytes(changed))

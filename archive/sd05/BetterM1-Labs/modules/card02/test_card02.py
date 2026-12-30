import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import card02 as card


class Samples(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory(dir=card.HERE)
        self.addCleanup(temp.cleanup)
        redirect = patch.object(card, 'HERE', Path(temp.name))
        redirect.start()
        self.addCleanup(redirect.stop)
        self.folder = card.generate()

    def test_reference(self):
        reference = Path(__file__).with_name('manifest.txt').read_text('ascii')
        self.assertEqual(reference, card.manifest())
        self.assertEqual(sum(card.SIZES), 1152514)
        self.assertEqual(len(list(self.folder.iterdir())), 9)
        for n in card.SIZES:
            self.assertRegex(card.filename(n), r'^F[0-9]{7}\.BIN$')
        self.assertEqual(card.verify(self.folder), [])

    def test_missing_empty_truncated_extra(self):
        (self.folder / card.filename(0)).unlink()
        (self.folder / card.filename(513)).write_bytes(card.payload(513)[:-1])
        (self.folder / card.filename(512)).write_bytes(card.payload(512) + b'x')
        errors = card.verify(self.folder)
        self.assertEqual(len(errors), 3)
        self.assertIn('missing', errors[0])
        self.assertIn('expected 512 bytes, got 513', errors[1])
        self.assertIn('expected 513 bytes, got 512', errors[2])

    def test_stale_sector_and_preserve_existing(self):
        path = self.folder / card.filename(4096)
        data = path.read_bytes()
        stale = data[:512] + data[:512] + data[1024:]
        path.write_bytes(stale)
        card.generate()
        self.assertEqual(path.read_bytes(), stale)
        self.assertIn('first difference at 512', card.verify(self.folder)[0])

    def test_last_byte_and_unrelated_files(self):
        (self.folder / 'OTHER.TXT').write_bytes(b'not part of CARD02')
        self.assertFalse(card.verify(self.folder))
        path = self.folder / card.filename(1048576)
        data = bytearray(path.read_bytes())
        data[-1] ^= 1
        path.write_bytes(data)
        self.assertIn('first difference at 1048575', card.verify(self.folder)[0])


if __name__ == '__main__':
    unittest.main()

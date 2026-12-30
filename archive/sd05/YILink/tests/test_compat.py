import unittest
from pathlib import Path
import tempfile
from yilink.compat import verify_loader, lock


class Compatibility(unittest.TestCase):
    def test_pair(self):
        pin = lock()
        self.assertEqual(pin['loader_version'], '0.1.0-rc.1')
        self.assertEqual(pin['sha256'], '29ba67e16017d42bee855695ae27b6341f47589190f5d442160ed317e77bb275')
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory)/'M1PLUS.BIN'
            for n in (0, pin['size'], pin['size']+1):
                path.write_bytes(bytes(n))
                with self.assertRaises(ValueError):
                    verify_loader(path)

import hashlib
import os
from pathlib import Path
from tempfile import TemporaryDirectory
from threading import Event
import unittest
from unittest.mock import patch

os.environ.setdefault('QT_QPA_PLATFORM', 'offscreen')

from PySide6.QtCore import QEventLoop, QTimer
from PySide6.QtWidgets import QApplication

from yilink.files import CHUNK_SIZE, FilePanel, transfer


class FileTests(unittest.TestCase):
    def setUp(self):
        temp = TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.src = Path(temp.name) / 'input.bin'
        self.src.write_bytes(b'ab' * CHUNK_SIZE + b'c')
        self.root = self.src.parent / 'development'
        self.cancel = Event()
        self.progress = []

    def copy(self, name='data.bin', callback=None):
        return transfer(self.src, self.root, name, callback or self.progress.append, self.cancel)

    def test_multichunk_and_empty(self):
        for name, data in [('测试.bin', self.src.read_bytes()), ('empty.bin', b'')]:
            with self.subTest(name=name):
                self.progress.clear()
                self.src.write_bytes(data)
                self.assertEqual(self.copy(name), hashlib.sha256(data).hexdigest())
                self.assertEqual((self.root / name).read_bytes(), data)
                self.assertEqual(self.progress, sorted(set(self.progress)))
                self.assertEqual(self.progress[-1], 100)
                self.assertIn(50, self.progress)
                if data:
                    self.assertTrue(any(0 < p < 50 for p in self.progress))
                    self.assertTrue(any(50 < p < 100 for p in self.progress))

    def test_name_restrictions(self):
        for name in ('', '.', '..', '../x', '..\\x', 'sub/x', 'C:x', '/tmp', '\\\\remote',
                     'file:stream', 'x.', 'x ', 'CON', 'nul.bin', 'com1 .txt', 'LPT¹', 'x\x00'):
            with self.subTest(name=name), self.assertRaises(ValueError):
                self.copy(name)
        self.assertFalse(self.root.exists())

    def test_never_replace_even_if_created_mid_copy(self):
        target = self.root / 'data.bin'

        def race(percent):
            if percent == 50:
                target.write_bytes(b'other')

        with self.assertRaises(FileExistsError):
            self.copy(callback=race)
        with self.assertRaises(FileExistsError):
            self.copy()
        self.assertEqual(target.read_bytes(), b'other')
        self.assertEqual(list(self.root.iterdir()), [target])

    def test_cancel_cleanup(self):
        with self.assertRaises(InterruptedError):
            self.copy(callback=lambda _: self.cancel.set())
        self.assertEqual(list(self.root.iterdir()), [])

    def test_readback_corruption(self):
        def corrupt(percent):
            if percent == 50:
                next(self.root.glob('.transfer-*/data')).write_bytes(b'error')

        with self.assertRaisesRegex(OSError, 'SHA-256'):
            self.copy(callback=corrupt)
        self.assertEqual(list(self.root.iterdir()), [])

    def test_panel_offline_job(self):
        app = QApplication.instance() or QApplication([])
        panel = FilePanel()
        panel._root = self.root
        self.assertFalse(panel.start.isEnabled())
        with patch('yilink.files.QFileDialog.getOpenFileName', return_value=(str(self.src), '')):
            panel.browse.click()
        panel.start.click()
        self.assertTrue(panel.is_busy())
        self.assertFalse(panel.start.isEnabled())
        loop = QEventLoop()
        timer = QTimer(loop)
        timer.timeout.connect(lambda: None if panel.is_busy() else loop.quit())
        timer.start(10)
        QTimer.singleShot(5000, loop.quit)
        loop.exec()
        self.assertFalse(panel.is_busy())
        self.assertEqual(panel.bar.value(), 100)
        self.assertIn(hashlib.sha256(self.src.read_bytes()).hexdigest(), panel.status.text())
        panel.close()
        app.processEvents()

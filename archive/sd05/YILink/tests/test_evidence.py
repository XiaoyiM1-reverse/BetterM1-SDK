import hashlib
import json
import os
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

os.environ.setdefault('QT_QPA_PLATFORM', 'offscreen')
from PySide6.QtWidgets import QApplication
from yilink.evidence import EvidencePanel


def single():
    rows = []

    def add(event, **fields):
        rows.append(dict(event=event, host_ms=300000+len(rows) if rows else 0,
                         session=123, **fields))

    def snap(i):
        add('snapshot', build=0x02000001, hit=i+1, elapsed_ms=300000+len(rows) if rows else 0,
            state=3 if i == 4 else 2, result=0, point=min(i, 3), line=(0, 33, 38, 43, 43)[i],
            watch=(0, 1, 3, 6, 6)[i])

    snap(0)
    snap(0)
    for size in (8192, 32):
        data = hashlib.shake_256(f'Alpha3-{size}'.encode()).digest(size)
        add('readback', size=size, sha256=hashlib.sha256(data).hexdigest())
        snap(0)
    for i, command in enumerate(('resume', 'step', 'step', 'resume')):
        rows.append(dict(rows[-1], event='ack', command=command, state=1,
                         elapsed_ms=300000+len(rows)))
        snap(i+1)
    add('application_pass', return_verified=False)
    return rows


def model(ro):
    rows = [dict(event='fixture_prepared', write_protected=True)] if ro else []
    rows += [dict(event='hello', identity='YL02', library_sha256='a'*64, seq=1),
             dict(event='upload_verified', dest='RAM', image='hello', seq=23)]
    if not ro:
        rows.append(dict(event='upload_verified', dest='SD', image='timer', seq=45))
    rows += [
        dict(event='arm_verified', dest='RAM', image='hello', verified_return=42,
             seq=33 if ro else 55, size=1164,
             sha256='8b2d9f3b972e87f8a6d6822254e46431a9757537ac601ed6d7c25fec25df6edb'),
        dict(event='modified_copy_rejected', dest='RAM', image='hello', slot_untouched=True),
        dict(event='arm_verified', dest='SD', image='timer', verified_return=3,
             seq=43 if ro else 65, size=1216,
             sha256='fee1cbb17d538e910b35b8ab284f5b79b9361d6c48cc84ebd4a86c158270ae33'),
        dict(event='modified_copy_rejected', dest='SD', image='timer', slot_untouched=True),
        dict(event='invalidated_then_recovered', dest='RAM', seq=69 if ro else 91),
        dict(event='readonly_verified', seq=80, write_calls=0) if ro else
        dict(event='rollback_verified', dest='SD', preserved='timer', seq=104),
        dict(event='pass', clean_unmount=True, requests=80 if ro else 104),
    ]
    return rows


class TestEvidence(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])

    def setUp(self):
        directory = TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.path = Path(directory.name) / 'test.jsonl'
        self.panel = EvidencePanel()
        self.addCleanup(self.panel.close)

    def load(self, rows):
        self.path.write_text('\n'.join(map(json.dumps, rows)), encoding='utf8')
        return self.panel.load_report(self.path)

    def test_application(self):
        rows = single()
        self.assertTrue(self.load(rows))
        self.assertIn('实机来源未证', self.panel.summary.text())
        self.assertEqual(self.panel.table.rowCount(), len(rows))
        self.assertFalse(self.load(rows[:-1]))
        self.assertIn('INCOMPLETE', self.panel.summary.text())
        for i, key, bad in [(0, 'session', None), (0, 'hit', True), (2, 'sha256', '0'*64),
                            (6, 'result', 1), (-1, 'return_verified', True), (1, 'elapsed_ms', 1)]:
            with self.subTest(key=key):
                rows = single()
                rows[i][key] = bad
                self.assertFalse(self.load(rows))

    def test_models(self):
        for ro in (True, False):
            self.assertTrue(self.load(model(ro)))
            self.assertIn('模拟', self.panel.summary.text())
            self.assertIn('只读' if ro else '回滚', self.panel.summary.text())
            self.assertEqual(self.panel.table.rowCount(), 10)
            for i, key, bad in [(3, 'sha256', 'c'*64), (4, 'slot_untouched', 1),
                                (5, 'verified_return', 42), (7, 'seq', 0),
                                (8, 'write_calls', False), (-1, 'clean_unmount', False)]:
                with self.subTest(ro=ro, key=key):
                    rows = model(ro)
                    rows[i][key] = bad
                    self.assertFalse(self.load(rows))
                    self.assertEqual(self.panel.table.rowCount(), 0)
            self.assertFalse(self.load(model(ro)[-1:]))
            self.assertFalse(self.load(model(ro) + [{'event': 'fail'}]))

    def test_bad_input_clears_result(self):
        self.assertTrue(self.load(model(True)))
        original = self.path.read_bytes()
        for raw in [b'', b'[]', b'\xff', b'\n'+original, b'x'*4097,
                    original.replace(b'"seq": 1', b'"seq": 1, "seq": 1', 1)]:
            self.path.write_bytes(raw)
            self.assertFalse(self.panel.load_report(self.path))
            self.assertNotIn('PASS', self.panel.summary.text())
            self.assertEqual(self.panel.table.rowCount(), 0)

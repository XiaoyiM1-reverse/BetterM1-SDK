import json
import os
import struct
import tempfile
import unittest
from pathlib import Path

os.environ.setdefault('QT_QPA_PLATFORM', 'offscreen')
from PySide6.QtWidgets import QApplication
from yilink.logs import LogPanel, decode_report, read_jsonl


ROOT = Path(__file__).resolve().parents[2]


def report(**fields):
    w = [0] * 128
    w[0], w[1], w[4] = 0x54414644, 1, 0x50314101
    w[16], w[17] = 0x745E4DE5, 41148
    w[32], w[33], w[35] = 0x32475845, 1, 1
    for key, value in fields.items():
        w[int(key[1:])] = value
    w[-1] = -sum(w) & 0xffffffff
    return struct.pack('<128I', *w)


class ReportTests(unittest.TestCase):
    def test_normal_and_failure(self):
        self.assertTrue(decode_report(report())['normal_return'])
        for data in (report(w2=11), report(w3=1), report(w26=2), report(w33=0),
                     report(w35=0), report(w16=0), report(w34=1), report(w32=0)):
            self.assertFalse(decode_report(data)['normal_return'])
        self.assertEqual(decode_report(report(w34=0xffffffff))['result'], -1)

    def test_bad_report(self):
        for data in (report()[:-1], report(w4=1), report(w0=0), report()[:511] + b'\0'):
            with self.assertRaises(ValueError):
                decode_report(data)

    def test_rc1_samples(self):
        folder = ROOT / 'BetterM1-Labs/out/YILoader_rc1_test'
        if not folder.exists():
            self.skipTest('外部 RC1 报告未安装')
        for name in ('HELLO', 'LOGGER', 'TIMER'):
            result = decode_report((folder / f'LCDFAT_{name}.BIN').read_bytes())
            self.assertEqual(result['sample'], name)
            self.assertTrue(result['normal_return'])


class LogTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])

    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.folder = Path(temp.name)
        self.panel = LogPanel(archive_dir=self.folder)
        self.addCleanup(self.panel.stop_archive)

    def test_run03(self):
        path = ROOT / 'p1a-logger-run03.jsonl'
        if not path.exists():
            self.skipTest('外部 run03 未安装')
        self.panel.load_jsonl(path)
        self.assertEqual(len(self.panel.events), 1004)
        self.assertIn('数据完成 · 1000', self.panel.delivery.text())
        self.assertIn('未核对', self.panel.report.text())
        self.panel.filter.setCurrentText('I')
        self.assertEqual(self.panel.view.blockCount(), 1001)
        self.assertFalse(list(self.folder.iterdir()))

    def test_live_filter_and_archive(self):
        p = self.panel
        p.filter.setCurrentText('W')
        events = [dict(event='ready'), dict(event='log', text='W/T 警告'),
                  dict(event='log', text='D/T 调试'), dict(event='complete', records=1000)]
        for e in events:
            p.append_event(e)
        path, = self.folder.glob('*.jsonl')
        self.assertEqual(read_jsonl(path), events)
        self.assertIn('警告', p.view.toPlainText())
        self.assertNotIn('调试', p.view.toPlainText())
        self.assertIn('未通过', p.delivery.text())
        p.append_event(dict(event='disconnected', data_complete=True))
        self.assertEqual(read_jsonl(path)[-1]['event'], 'disconnected')
        self.assertIn('未核对', p.report.text())
        card = self.folder / 'LCDFAT.BIN'
        card.write_bytes(report())
        p.load_report(card)
        self.assertIn('· 正常返回', p.report.text())
        self.assertIn('未通过', p.delivery.text())
        p.append_event(dict(event='ready'))
        self.assertIn('未核对', p.report.text())
        self.assertEqual(len(list(self.folder.glob('*.jsonl'))), 2)

    def test_bad_line(self):
        path = self.folder / 'broken.jsonl'
        path.write_text('{"event":"ready"}\n{', encoding='utf8')
        with self.assertRaisesRegex(ValueError, '第 2 行'):
            self.panel.load_jsonl(path)

    def test_replay_requires_contiguous_session_and_summary(self):
        path = self.folder / 'sample.jsonl'
        events = [dict(event='hello', identity='LOGGER')]
        events.extend(dict(event='log', seq=i, text=f'I/LOGGER  session=1 seq={i}')
                      for i in range(1, 1001))
        events.extend([dict(event='log', seq=1001, text='I/LOGGER session=1 done=1000 dropped=0'),
                       dict(event='complete', records=1000)])
        for records in (events, events[:12] + events[13:], events[:-2] + events[-1:],
                        events[:5] + [dict(events[5], text='I/LOGGER session=2 seq=5')] + events[6:]):
            path.write_text('\n'.join(map(json.dumps, records)), encoding='utf8')
            self.panel.load_jsonl(path)
            self.assertEqual('数据完成 · 1000' in self.panel.delivery.text(), records is events)

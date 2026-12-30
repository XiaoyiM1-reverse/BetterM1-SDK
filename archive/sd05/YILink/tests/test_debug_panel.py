import json
import os
import threading
import time
import unittest
from dataclasses import replace
from pathlib import Path
from tempfile import TemporaryDirectory
from types import SimpleNamespace
from unittest.mock import patch

os.environ.setdefault('QT_QPA_PLATFORM', 'offscreen')
from PySide6.QtCore import Qt
from PySide6.QtTest import QTest
from PySide6.QtWidgets import QApplication

from yilink.debug_client import DONE, EXITING, FAULT, PAUSED, RUNNING, DebugError, DebugStatus
from yilink.debug_panel import DebugPanel


class Device:
    port = 'COM99'
    elapsed_ms = 3.5
    can_act = can_finish = True

    def __init__(self):
        self.calls = []
        self.threads = []
        self.current = DebugStatus(1, 2, 3, PAUSED, 0, 4, 125, 42, 1000)

    def record(self, name):
        self.calls.append(name)
        self.threads.append(threading.get_ident())
        return self.current

    def connect(self):
        return self.record('connect')

    def query(self):
        return self.record('query')

    def step(self):
        self.current = replace(self.current, hit=4)
        return self.record('step')

    def resume(self):
        self.current = replace(self.current, state=RUNNING)
        return self.record('resume')

    def finish(self):
        self.current = replace(self.current, state=EXITING)
        return self.record('finish')

    def close(self):
        self.record('close')

    def reconnect(self):
        return self.record('reconnect')


class DebugPanelTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])

    def setUp(self):
        self.device = Device()
        self.client = self.enterContext(patch('yilink.debug_panel.DebugClient', return_value=self.device))
        self.ports = self.enterContext(patch('yilink.debug_panel.comports', return_value=[
            SimpleNamespace(device='COM99', vid=0xfffe, pid=0x0cdc)]))
        self.panel = DebugPanel()
        self.busy = []
        self.panel.busy_changed.connect(self.busy.append)
        self.panel.show()
        self.panel.activateWindow()
        self.app.processEvents()
        self.addCleanup(self.panel.close)
        self.addCleanup(self.panel.shutdown)

    def until(self, condition):
        deadline = time.monotonic() + 3
        while not condition():
            if time.monotonic() >= deadline:
                self.fail(f'{self.panel.detail.text()} {self.device.calls}')
            QTest.qWait(10)

    def connect(self):
        self.panel.connect_button.click()
        self.until(self.panel.buttons['resume'].isEnabled)

    def idle(self):
        self.until(lambda: not self.panel.is_busy())

    def test_ram4_exclusion_and_result(self):
        self.device.current = replace(self.device.current, build=0x04000001)
        state = [0]
        def residency(cmd=0x35):
            if cmd == 0x34:
                state[0] = 1
            return (state[0],300000,300,0,0xffffffff,0,0,8192,256)
        self.device.residency = residency
        self.connect()
        self.panel.ram_button.click()
        self.until(lambda: self.panel.ram_state == 1 and self.panel.ram_button.isEnabled())
        self.assertFalse(self.panel.buttons['step'].isEnabled())
        state[0] = 2
        self.until(lambda: self.panel.buttons['step'].isEnabled())
        self.assertIn('通过',self.panel.ram.text())
        self.assertFalse(self.panel.ram_button.isEnabled())
        self.assertEqual([e['ram4'][0] for e in self.panel.events if 'ram4' in e],[0,1,2])

    def test_keys_poll_and_completion(self):
        self.connect()
        values = self.panel.values
        self.assertIn('0x0000002A', values['watch'].text())
        self.assertEqual(values['elapsed'].text(), '1000 ms')
        seen = values['seen'].text()
        self.assertRegex(seen, r'^\d\d:\d\d:\d\d\.\d{3}$')
        self.until(lambda: 'query' in self.device.calls)
        self.assertEqual(values['seen'].text(), seen)
        QTest.keyClick(self.panel, Qt.Key.Key_F10)
        self.assertFalse(self.panel.buttons['step'].isEnabled())
        self.until(lambda: values['hit'].text() == '4')
        QTest.keyClick(self.panel, Qt.Key.Key_F5)
        self.until(lambda: values['state'].text() == '运行中')
        self.assertFalse(any(b.isEnabled() for b in self.panel.buttons.values()))
        self.device.current = replace(self.device.current, state=DONE, result=-3)
        self.idle()
        self.assertEqual(values['result'].text(), '-3')
        self.assertIn('运行中 → 已完成', self.panel.timeline.toPlainText())
        self.assertIn('返回值 -3', self.panel.detail.text())
        self.assertEqual(sum(e.get('state') == DONE for e in self.panel.events), 1)
        self.assertEqual(self.busy, [True, False])
        self.assertEqual(self.device.calls[-1], 'close')
        self.assertNotIn(threading.get_ident(), self.device.threads)
        self.assertEqual(len(set(self.device.threads)), 1)

    def test_finish_ack_is_not_program_result(self):
        self.connect()
        QTest.keyClick(self.panel, Qt.Key.Key_F5, Qt.KeyboardModifier.ShiftModifier)
        self.idle()
        self.assertIn('finish', self.device.calls)
        self.assertEqual(self.panel.values['result'].text(), '—')
        self.assertIn('退出', self.panel.detail.text())
        self.assertIn('未证实程序返回', self.panel.timeline.toPlainText())
        self.assertIsNone(self.panel.events[-1]['result'])

    def test_watch_changes_and_export(self):
        self.assertFalse(self.panel.save_button.isEnabled())
        self.connect()
        self.device.current = replace(self.device.current, elapsed_ms=1100)
        self.until(lambda: self.panel.values['elapsed'].text() == '1100 ms')
        self.assertEqual(self.panel.values['exchange'].text(), '3.5 ms')
        self.assertEqual(len(self.panel.events), 2)
        self.device.current = replace(self.device.current, watch=99, elapsed_ms=1200)
        self.until(lambda: 'WATCH 99' in self.panel.timeline.toPlainText())
        self.device.current = replace(self.device.current, state=DONE, result=-8)
        self.idle()
        with TemporaryDirectory() as folder:
            path = Path(folder) / '记录.jsonl'
            with patch('yilink.debug_panel.QFileDialog.getSaveFileName', return_value=(str(path), '')):
                self.panel.save_button.click()
            entries = [json.loads(line) for line in path.read_text(encoding='utf8').splitlines()]
        self.assertEqual([e.get('watch') for e in entries], [None, 42, 99, 99])
        self.assertEqual(entries[2]['elapsed_ms'], 1200)
        self.assertEqual(entries[2]['exchange_ms'], 3.5)
        self.assertIsNone(entries[2]['result'])
        self.assertEqual(entries[-1]['result'], -8)

    def test_timeout_does_not_prove_return(self):
        def timeout():
            self.device.elapsed_ms = 1001.2
            raise DebugError('DBG2 0x32: DBG2 timed out; reconnect required')

        self.device.step = timeout
        self.connect()
        self.panel.buttons['step'].click()
        self.idle()
        self.assertIn('通信超时', self.panel.values['state'].text())
        self.assertIn('未证实程序返回', self.panel.detail.text())
        self.assertEqual(self.panel.events[-1]['event'], 'timeout')
        self.assertEqual(self.panel.events[-1]['exchange_ms'], 1001.2)
        self.assertEqual(self.panel.values['result'].text(), '—')

    def test_lost_reply_and_reconnect(self):
        def lost():
            self.device.record('step')
            raise OSError('lost reply')

        self.device.step = lost
        self.connect()
        self.panel.buttons['step'].click()
        self.idle()
        self.assertIn('结果未知', self.panel.detail.text())
        self.assertIn('lost reply', self.panel.detail.text())
        self.device.current = replace(self.device.current, state=FAULT, result=-1)
        self.panel.connect_button.click()
        self.idle()
        self.assertEqual(self.device.calls.count('step'), 1)
        self.assertIn('reconnect', self.device.calls)
        self.assertEqual(self.panel.values['result'].text(), '-1')
        self.assertIn('异常码 -1', self.panel.detail.text())
        self.assertIn('lost reply', self.panel.timeline.toPlainText())

    def test_exclusion_and_shutdown(self):
        self.panel.set_available(False)
        self.panel.connect_button.click()
        self.assertFalse(self.panel.is_busy())
        self.panel.set_available(True)
        self.connect()
        self.panel.shutdown()
        self.panel.shutdown()
        self.app.processEvents()
        self.assertEqual(self.busy, [True, False])
        self.assertEqual(self.device.calls[-1], 'close')
        self.assertNotIn('finish', self.device.calls)

    def test_ambiguous_ports(self):
        self.ports.return_value *= 2
        self.panel.connect_button.click()
        self.idle()
        self.client.assert_not_called()
        self.assertIn('2 个', self.panel.detail.text())

    def test_immediate_shutdown(self):
        self.panel.connect_button.click()
        self.panel.shutdown()
        self.app.processEvents()
        self.assertFalse(self.panel.is_busy())
        self.assertFalse(any(b.isEnabled() for b in self.panel.buttons.values()))
        self.assertEqual(self.busy, [True, False])

    def test_stale_click_during_poll(self):
        started = threading.Event()
        release = threading.Event()

        def poll():
            started.set()
            release.wait(2)
            return replace(self.device.current, hit=9)

        self.device.query = poll
        self.connect()
        self.until(started.is_set)
        self.panel.buttons['step'].click()
        release.set()
        self.until(lambda: '未发送' in self.panel.detail.text())
        self.assertEqual(self.panel.values['hit'].text(), '9')
        self.assertNotIn('step', self.device.calls)

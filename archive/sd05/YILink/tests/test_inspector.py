import hashlib
import os
import struct
import unittest
from io import BytesIO
from pathlib import Path
from unittest.mock import patch

os.environ.setdefault('QT_QPA_PLATFORM', 'offscreen')
from PySide6.QtWidgets import QApplication
from yilink.inspector import InspectorPanel, Snapshot, decode_snapshot, diff_snapshots

ROOT = Path(__file__).resolve().parents[2]
LABS = ROOT / 'BetterM1-Labs/out'
R0 = ROOT / '实机记录/boot02_r0/R0SNAP_real.BIN'
ACTIVE = LABS / 'usb-hosted-active/a1809113'
HOST = LABS / 'usb-hosted/2e7f898e/hosted/LCDFAT.BIN'
# Same capture in standalone checkouts without the adjacent Labs workspace.
HOST_BYTES = bytes.fromhex(
    '44464154010000000000000000000000e1d31d210020e900341200002300000023000000a5c20600'
    '00000000d0b81800010000007c51000000000000000000006662f9c77c2500000000000003000000'
    '00000000000000000000000000000000000000007c250000000000000200000000405e0102000000'
    '2300000000000000455847320100000001464c4501000000' + '00' * 112 +
    '55534731e1d31d2100405f410000000010402de910402de9'
    '0100000000000000010000000000000010402de910402de900000000b70100000100000013000000'
    '55484431fa19000064000000c63c0000000000001f0000000000000000000000fa19000000000000'
    '0a1a00000100000001000000ba3b000000000000bb3b000001000000010000000a1a000000000000'
    '10001bb71de87a0000000000000000000000000013000000ba3b00000000000010001bb75f233600'
    '00000000000000000000000013000000c63c00000000000010001bb7e2c768000000000000000000'
    '00000000130000000000000000000000000000000000000000000000f53f82b8')
# Verbatim words from workbench/firmware/yiloader/out/lab2_b619/YLB619.BIN.
B619 = struct.pack('<32I', 0x39313659, 1, 0x60000013, 0x2760, 0xC17D8F48, 0x415DC740,
                   0xC17D8F48, 0x415DC710, 0x60000013, 0, 0x6190CAFE, 0x1234ABCD,
                   0x19003208, 3, 0xFFFFFFFE, 3, 19, 0x415DA740, 0x619600D, 0x60000013,
                   0x619A5A5A, 1, *([0] * 9), 0x6B40EA9B)


def altered(data, index, value):
    words = list(struct.unpack(f'<{len(data)//4}I', data))
    words[index] = value
    words[-1] = -sum(words[:-1]) & 0xffffffff
    return struct.pack(f'<{len(words)}I', *words)


class InspectorTests(unittest.TestCase):
    def test_diff_bits_and_filters(self):
        a = decode_snapshot(B619)
        b = decode_snapshot(altered(B619, 8, 0xF0000013))
        text = diff_snapshots(a, b, 'CPU changed confirmed')
        self.assertIn('CPSR main', text)
        self.assertIn('XOR 0x90000000 · 变化位 28,31', text)
        self.assertNotIn('入口', text)
        self.assertIn('无匹配字段', diff_snapshots(a, b, 'irq 变化'))
        self.assertIn('0x415DC710', a.render('栈 main'))
        self.assertNotIn('CPSR', a.render('stack'))
        self.assertIn('接入 Timer CTRL', decode_snapshot(HOST_BYTES).render('时钟 ctrl'))
        with self.assertRaises(ValueError):
            diff_snapshots(a, decode_snapshot(HOST_BYTES))

    def test_diff_partial_validity(self):
        a = Snapshot('test', {'入口': 19}, peripherals={'USB VDMA': None}, low_byte=True)
        b = Snapshot('test', {'入口': 147}, peripherals={'USB VDMA': 0}, low_byte=True)
        text = diff_snapshots(a, b, 'dma changed')
        self.assertIn('未知（未采样） → 0x00000000 · 有效性变化', text)
        self.assertNotIn('XOR', text)
        self.assertNotIn('VDMA', diff_snapshots(b, a, 'dma 已确认'))
        self.assertIn('0x00000000', b.render('dma confirmed'))
        masks = diff_snapshots(a, b, 'irq dma confirmed')
        self.assertIn('变化位 7', masks)
        self.assertNotIn('V=', masks)
        self.assertIn('无匹配字段', diff_snapshots(a, a, 'changed'))

    def test_panel_compare_and_reset(self):
        app = QApplication.instance() or QApplication([])
        panel = InspectorPanel()
        self.assertFalse(panel.compare.isEnabled())
        with patch.object(Path, 'open', side_effect=[BytesIO(B619), BytesIO(altered(B619, 8, 19)),
                                                    BytesIO(HOST_BYTES), BytesIO(b'bad')]):
            panel.load_report(Path('A.bin'))
            self.assertTrue(panel.compare.isEnabled())
            panel.load_report(Path('B.bin'), compare=True)
            panel.query.setText('cpu changed')
            self.assertIn('变化位 29,30', panel.view.toPlainText())
            with self.assertRaises(ValueError):
                panel.load_report(Path('C.bin'), compare=True)
            panel.query.clear()
            self.assertNotIn('→', panel.view.toPlainText())
            self.assertIn('B619', panel.view.toPlainText())
            with self.assertRaises(ValueError):
                panel.load_report(Path('bad.bin'))
            panel.query.setText('cpu')
            self.assertFalse(panel.view.toPlainText())
            self.assertFalse(panel.compare.isEnabled())
        panel.close()
        app.processEvents()

    def test_real_b619(self):
        self.assertEqual(hashlib.sha256(B619).hexdigest(),
                         '0a46dfefd2feb477eba77c3774cac15cb27f199626a4abec7006e53cab0f407a')
        snapshot = decode_snapshot(B619)
        self.assertEqual(snapshot.cpsr['入口'], 0x60000013)
        self.assertEqual(snapshot.sp['main'], 0x415DC710)
        self.assertEqual(snapshot.peripherals['SYS_B'], 0x19003208)
        self.assertIn('SVC / ARM', snapshot.render())
        self.assertIn('IRQ 未屏蔽', snapshot.render())

    def test_invalid_b619(self):
        for data in (B619[:-1], B619+b'X', B619[:-1]+b'X', altered(B619, 0, 1),
                     altered(B619, 1, 2), altered(B619, 22, 1), altered(B619, 6, 0),
                     altered(B619, 8, 0x93), altered(B619, 12, 0)):
            with self.assertRaises(ValueError):
                decode_snapshot(data)

    @unittest.skipUnless(R0.is_file(), 'external BOOT-02 capture')
    def test_real_r0(self):
        data = R0.read_bytes()
        result = decode_snapshot(data)
        self.assertFalse(result.sp)
        self.assertEqual(len(result.peripherals), 15)
        self.assertIn('SDHCI Present 0x21A00024  0x00000000', result.render())
        self.assertIn('未知', result.render())
        with self.assertRaises(ValueError):
            decode_snapshot(altered(data, 20, 0))

    def test_hosted(self):
        data = HOST_BYTES
        self.assertEqual(hashlib.sha256(data).hexdigest(),
                         'b288907b1286837355bdca8cb46bfe863c03ae11f2542c702a91aeddb34a4af5')
        report = decode_snapshot(data)
        self.assertEqual(report.sp['入口'], 0x415f4000)
        self.assertEqual(report.peripherals['接入 Timer CTRL'], 0xb71b0010)
        self.assertIn('高位未知', report.render())
        self.assertNotIn('V=', report.render())
        for i, value in [(65, 0), (64, 0), (35, 0), (105, 0x113), (105, 0)]:
            with self.assertRaises(ValueError):
                decode_snapshot(altered(data, i, value))

    @unittest.skipUnless((ACTIVE / 'LCDFAT_new.BIN').exists(), 'external ACTIVE capture')
    def test_active_missing_vs_zero(self):
        early = decode_snapshot((ACTIVE / 'LCDFAT.BIN').read_bytes())
        self.assertIsNone(early.cpsr['返回'])
        self.assertIsNone(early.peripherals['退出 USB VDMA'])
        done = decode_snapshot((ACTIVE / 'LCDFAT_new.BIN').read_bytes())
        self.assertEqual(done.peripherals['退出 USB VDMA'], 0)
        self.assertEqual(done.peripherals['初始 USB MAIN'], 0xf420)
        isolated = decode_snapshot((ACTIVE.parent / 'b0cf2ce3/LCDFAT.BIN').read_bytes())
        self.assertIsNone(isolated.cpsr['返回'])
        self.assertIn('未恢复', isolated.render())

    @unittest.skipUnless((LABS / 'irq-window').exists(), 'external IRQ captures')
    def test_window(self):
        for folder, mask in [('31331c38/all', 192), ('b9aad1f5/irq', 128),
                             ('67aa2b0b/fiq', 64), ('b5c5a104/baseline', 0)]:
            data = (LABS / 'irq-window' / folder / 'LCDFAT.BIN').read_bytes()
            result = decode_snapshot(data)
            self.assertEqual(result.cpsr['窗口'], 19 | mask)
            self.assertEqual('IRQ 已屏蔽' in result.render(), bool(mask & 128))
            self.assertEqual('FIQ 已屏蔽' in result.render(), bool(mask & 64))
            with self.assertRaises(ValueError):
                decode_snapshot(altered(data, 66, mask ^ 64))

    def test_panel_clears_on_error(self):
        app = QApplication.instance() or QApplication([])
        panel = InspectorPanel()
        self.assertLess(panel.minimumSizeHint().width(), 480)
        self.assertTrue(panel.view.isReadOnly())
        if HOST.is_file():
            panel.load_report(HOST)
            self.assertIn('USB HOSTED', panel.view.toPlainText())
        with self.assertRaises(ValueError):
            panel.load_report(Path(__file__))
        self.assertFalse(panel.view.toPlainText())
        panel.close()
        app.processEvents()

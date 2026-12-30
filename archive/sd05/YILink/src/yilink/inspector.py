"""Read-only camera snapshots. No transport or project-specific build tools required."""
import struct
import zlib
from dataclasses import dataclass, field
from pathlib import Path

from PySide6.QtCore import Qt
from PySide6.QtWidgets import (QFileDialog, QHBoxLayout, QLabel, QLineEdit, QPlainTextEdit, QPushButton,
                               QVBoxLayout, QWidget)

MODES = {16: 'USR', 17: 'FIQ', 18: 'IRQ', 19: 'SVC', 23: 'ABT', 27: 'UND', 31: 'SYS'}
MMIO = {
    0x30150040: 'Audio DMA', 0x301500C0: 'Audio CTRL', 0x30150028: 'Audio',
    0x30150080: 'Audio', 0x30150020: 'Audio', 0x30150150: 'Audio', 0x30150154: 'Audio',
    0x301900C0: 'Display', 0x301903F0: 'Display', 0x30100500: 'Display',
    0x21A00024: 'SDHCI Present', 0x301B00C4: 'JPEG Low', 0x301B10C4: 'JPEG High',
    0x30180000: 'ISP', 0x3018001C: 'ISP',
}
UNKNOWN = '未知（未采样）'
GROUPS = {'cpu': 'CPU', 'irq': 'IRQ', 'clock': '时钟', 'dma': 'DMA', 'stack': '栈',
          'other': '外设'}


def _group(name):
    if name.startswith('栈'):
        return 'stack'
    if 'IRQ52' in name:
        return 'irq'
    if 'DMA' in name:
        return 'dma'
    if 'Clock' in name or 'Timer' in name or name in ('开始', '结束'):
        return 'clock'
    return 'other'


def _fields(snapshot):
    for phase, value in snapshot.cpsr.items():
        yield ('cpu', f'CPSR {phase}'), value
        yield ('irq', f'IRQ/FIQ {phase} [7:6]'), None if value is None else value & 0xC0
    for name, value in snapshot.sp.items():
        yield ('stack', f'SP {name}'), value
    if not snapshot.sp:
        yield ('stack', 'SP'), None
    for name, value in snapshot.peripherals.items():
        yield (_group(name), name), value


def _format(key, value, low_byte):
    if value is None:
        return UNKNOWN
    group, name = key
    if group == 'irq' and name.startswith('IRQ/FIQ'):
        masks = '  '.join(f'{label} {"已屏蔽" if value & bit else "未屏蔽"}'
                          for label, bit in [('IRQ', 128), ('FIQ', 64)])
        return f'0x{value:02X}  {masks}'
    if group != 'cpu':
        return f'0x{value:08X}'
    raw = f'0x{value:02X}' if low_byte else f'0x{value:08X}'
    state = 'Thumb' if value & 32 else 'ARM'
    text = f'{raw}  {MODES[value & 31]} / {state}'
    if not low_byte:
        text += '  ' + ' '.join(f'{flag}={value >> bit & 1}'
                                for bit, flag in enumerate('V C Z N'.split(), 28))
    return text


@dataclass
class Snapshot:
    kind: str
    cpsr: dict[str, int | None] = field(default_factory=dict)
    sp: dict[str, int] = field(default_factory=dict)
    peripherals: dict[str, int | None] = field(default_factory=dict)
    low_byte: bool = False
    detail: str = ''

    def render(self, query: str = '') -> str:
        return _render(self, None, query)


def diff_snapshots(before: Snapshot, after: Snapshot, query: str = '') -> str:
    _check((before.kind, before.low_byte) == (after.kind, after.low_byte),
           '请选择相同类型、相同位宽的报告')
    return _render(before, after, query)


def _render(before, after, query):
    tokens = set(query.casefold().split())
    groups = {k for k, label in GROUPS.items() if k in tokens or label.casefold() in tokens}
    confirmed = bool(tokens & {'confirmed', '已确认'})
    changed = bool(tokens & {'changed', '变化'})
    keywords = tokens.difference(GROUPS, (v.casefold() for v in GROUPS.values()),
                                 {'confirmed', '已确认', 'changed', '变化', 'all', '全部'})
    lines = [before.kind, before.detail if after is None else f'A: {before.detail}\nB: {after.detail}']
    if before.low_byte:
        lines.append('CPSR [7:0]，高位未知')
    left = dict(_fields(before))
    right = left if after is None else dict(_fields(after))
    rows = []
    for key in left | right:
        group, name = key
        a, b = left.get(key), right.get(key)
        valid = a is not None and b is not None
        if (groups and group not in groups) or (confirmed and not valid):
            continue
        if changed and (after is None or a == b):
            continue
        row = f'[{GROUPS[group]}] {name}  ' + _format(key, a, before.low_byte)
        if after is not None:
            row += ' → ' + _format(key, b, after.low_byte)
            if not valid:
                row += ' · ' + ('有效性变化' if a != b else '均未采样')
            elif a == b:
                row += ' · 未变化'
            else:
                xor = a ^ b
                bits = ','.join(str(i) for i in range(xor.bit_length()) if xor & (1 << i))
                row += f' · XOR 0x{xor:08X} · 变化位 {bits}'
        if valid:
            row += ' · 已确认'
        if all(word in row.casefold() for word in keywords):
            rows.append(row)
    return '\n'.join(lines + [''] + (rows or ['无匹配字段']))


def _check(ok, message):
    if not ok:
        raise ValueError(message)


def _b619(w):
    _check(not any(w[22:31]) and w[21] <= 1, 'B619 保留字或状态无效')
    top = 0x415DA000 + w[3] - 32
    _check(8480 < w[3] <= 77488 and not top % 32 and w[5] == top and w[17] == top - 8192
           and w[17] <= w[7] < top and not w[7] % 8 and w[4] == w[6] != 0
           and not w[17] <= w[4] < top, 'B619 栈布局或恢复值异常')
    _check(w[16] == 19 and all(w[i] & 63 == 19 and w[i] & 255 == w[2] & 255
                               for i in (2, 8, 19)), 'B619 CPSR 不一致')
    passed = (w[9:12] == (0, 0x6190CAFE, 0x1234ABCD) and w[12] not in (0, 0xffffffff)
              and w[13:16] == (3, 0xfffffffe, 3) and w[18] == 0x619600D and w[20] == 0x619A5A5A)
    _check(not w[21] or passed, 'B619 自检结果矛盾')
    return Snapshot('B619 · Y619 v1', {'入口': w[2], 'main': w[8], '返回': w[19]},
                    {'调用帧': w[4], '栈顶': w[5], 'main': w[7], '恢复': w[6], '栈底': w[17]},
                    {'SYS_B': w[12]}, detail='自检通过' if w[21] else '自检未通过')


def _window(g):
    mask = g[2]
    _check(mask in (0, 64, 128, 192) and g[3:9] == (1200, 0x415F4000, 19, 0, 19 | mask, 19),
           'IRQ WINDOW 屏蔽位或栈异常')
    ctrl, start, end, ticks, loops, fault = g[9:15]
    _check(ctrl in (0xB71B0010, 0xB71B0050) and max(start, end) < 12000000 and not fault
           and 0 < loops <= 4096 and 1200 <= ticks <= 6000000 and ticks == (end-start) % 12000000,
           'IRQ WINDOW 计时不一致')
    return Snapshot('IRQ WINDOW · IFW3', {'入口': g[5], '窗口': g[7], '恢复': g[8]},
                    {'入口': g[4]}, {'Timer CTRL': ctrl, '开始': start, '结束': end},
                    low_byte=True, detail=f'{ticks} ticks')


def _usb(g, retained):
    active = g[0] == 0x33475355
    owner = g[0] == 0x32475355
    _check(active or owner or g[0] == 0x31475355, '未知 HOSTED 布局')
    _check(0x415F2000 <= g[2] <= 0x415F4000 and not g[2] % 8 and g[13] <= 2000
           and max(g[8], g[14]) <= 1 and g[12] <= (15 if active else 10), 'HOSTED 字段异常')
    for i in (24, 29):
        _check(g[i+3] <= 1 and g[i+4] <= 200 and not (g[i+1] and g[i+3]), '心跳字段异常')
    if not g[12]:
        _check(g[8] and g[15] == 19 and g[27] and g[32] and g[6] == 1 and not g[9]
               and g[10:12] == (0xE92D4010,) * 2, 'HOSTED 成功标志矛盾')
    kind = 'ACTIVE' if active else 'OWNER' if owner else 'HOSTED'
    result = Snapshot('USB HOSTED · ' + kind, sp={'入口': g[2]}, low_byte=True,
                      detail=f'Tag 0x{g[1]:08X} · 诊断码 {g[12]}')
    if active:
        _check(max(g[16], g[17], g[23]) <= 511 and max(g[34], g[35], g[41]) <= 5
               and g[50] <= 9 and max(g[55:57]) <= 1 and g[62] <= 3, 'ACTIVE 阶段异常')
        if retained:
            _check(g[12] == 14 and g[50] == 9 and g[62], '隔离报告状态异常')
            result.detail += ' · DBG5 隔离，未恢复'
        elif not g[12]:
            _check(g[34:36] == (5, 5) and g[50] == 8 and g[52] and not any((g[41], g[51], g[62])),
                   'ACTIVE 返回状态矛盾')
        result.detail += f' · 阶段 {g[50]}'
        for phase, offset, sampled in [('初始', 42, g[34] == 5 or retained), ('退出', 46, g[35] == 5)]:
            for i, name in enumerate(('MAIN', 'PHY', 'VDMA', 'Activity')):
                result.peripherals[f'{phase} USB {name}'] = g[offset+i] if sampled else None
        result.peripherals['Timer CTRL'] = g[39] if g[34] == 5 else None
    else:
        _check(g[2] == 0x415F4000 and (owner or g[16] == 0x31444855)
               and g[18] <= (2000 if owner else 100), 'HOSTED 快照头异常')
        for phase, i in [('接入前', 34), ('接入', 42), ('观察后', 50)]:
            cpu = g[i+7] or None
            _check((g[12] or cpu == 19) and (cpu or not any(g[i:i+7])), 'HOSTED 快照不完整')
            result.cpsr[phase] = cpu
            for j, name in enumerate(('Mode', 'Timer CTRL', 'Timer Count', 'Clock'), 1):
                result.peripherals[f'{phase} {name}'] = g[i+j] if cpu else None
        if owner:
            for phase, i in [('接入前', 16), ('接入', 17), ('区间', 23)]:
                _check(g[i] <= 255, 'OWNER IRQ 标记异常')
                for bit, name in [(4, 'Enabled'), (5, 'Pending')]:
                    result.peripherals[f'{phase} IRQ52 {name}'] = None if g[12] else g[i] >> bit & 1
    result.cpsr['返回'] = g[15] or None
    return result


def _mem(w):
    long = w[0] == 0x524c4d59
    base = 0x415e4000 if long else 0x415de000
    _check(w[0] in (0x524c4d59, 0x314c4d59) and w[2:5] == (base,65536,4096)
           and not w[12] and w[5] <= (255 if long else 31), 'MEM 布局或标志错误')
    if long:
        _check(w[57] in (60000,300000) and w[58] == 10000 and w[92] == 0x53494d31
               and w[22] == 106528 and w[94] == 0, 'L1R 模拟时基不匹配')
        rounds = 1 + w[57] // w[58]
        times = w[61:61+rounds]
        timing = (times == tuple(range(0, w[57]+1, 10000)) and w[93] == 16384
                  and w[59] == rounds-1 and w[60] == w[57] and not any(w[61+rounds:92]))
    else:
        _check(w[22] == 81952 and not any(w[57:95]), 'L1 报告预留字段异常')
        rounds, timing = 6, True
    _check(w[6] < rounds and w[18] <= rounds and w[13] <= 16*rounds, 'MEM 进度越界')
    seed = 0x4d314c31
    reference = bytearray()
    for off in range(0, 65536, 4):
        seed = (seed * 1664525 + 1013904223) & 0xffffffff
        value = seed if long or w[6] >= 3 else ((base+off)^0x5aa55aa5,0x55aa55aa,0xaa55aa55)[w[6]]
        reference.extend(struct.pack('<I',value))
    fields = {'数据起点': base, '数据字节': w[3], '错误标志': w[5], '栈水位 B': w[11],
              '首错地址': w[23] or None, '页错误掩码': w[19], '镜像长度': w[22]}
    pages = max(0,min(16,w[13]-w[6]*16))
    bad = 0
    for i in range(16):
        crc = zlib.crc32(reference[i*4096:(i+1)*4096])
        fields[f'页 {i:02} CRC'] = w[24+i] if i < pages else None
        if i < pages and (w[24+i] != crc or w[40+i] != crc):
            bad |= 1 << i
    fields['独立 CRC 差异'] = bad
    if long:
        fields['Timer 目标 ms'] = w[57]
        fields['Timer 最后应答 ms'] = None if w[60] == 0xffffffff else w[60]
    stack_ok = (w[9] == 0x415de420 and w[9]-w[11] <= w[56]) if long else (
        not w[9]%32 and 0x415da440 <= w[9]-8192 and w[9] <= base-64)
    complete = (timing and stack_ok and not w[56]%8 and not (bad or w[5] or w[19] or w[23]) and w[7] == 0xffffffff
                and not (w[16] | w[17]) and w[14] == int.from_bytes(reference[:4],'little')
                and w[15] == int.from_bytes(reference[-4:],'little')
                and w[6] == rounds-1 and w[18] == rounds and w[13] == rounds*16
                and w[8] == w[10] != 0 and 0 < w[11] < 8192 and w[9]-8192 <= w[56] < w[9]
                and w[20]&63 == 19 and not ((w[20]^w[21])&255))
    return Snapshot('MEM-L1R · 仅模拟' if long else 'MEM-L1', {'入口':w[20], '返回':w[21]},
                    {'宿主':w[8], '私有':w[56], '恢复':w[10]}, fields,
                    detail=f'{w[18]}/{rounds} 轮 · {w[13]} 页次 · 栈 {w[11]} B · '
                           + ('报告复核通过' if complete else '异常或未完成'))


def decode_snapshot(data: bytes) -> Snapshot:
    _check(len(data) in (128, 384, 512, 712), '报告长度异常')
    w = struct.unpack(f'<{len(data)//4}I', data)
    _check(not sum(w) & 0xffffffff and w[1] == 1, '校验和或版本错误')
    if len(data) == 128:
        _check(w[0] == 0x39313659, '非 B619 报告')
        result = _b619(w)
    elif len(data) == 384:
        result = _mem(w)
    elif len(data) == 712:
        _check(w[0] == 0x31534C59 and w[2] == 712 and w[19] == 15 and w[20:50:2] == tuple(MMIO),
               'R0 快照头或 MMIO 地址异常')
        result = Snapshot('BOOT-02 · R0', {'入口': w[4]}, peripherals={
            f'{MMIO[w[i]]} 0x{w[i]:08X}': w[i+1] for i in range(20, 50, 2)})
    elif w[0] == 0x35474244:
        _check(w[2] == 0x33475355 and w[3] and w[65] == 0x524B4C43 and not any(w[108:127]),
               'DBG5 快照头异常')
        result = _usb(w[2:65], True)
    else:
        _check(w[0] == 0x54414644 and not any(w[2:4]) and w[4] == w[65] != 0
               and w[5] and 0 < w[6] <= 65535 and w[7] == w[8] == w[30] and 0 < w[30] <= 1024
               and w[9] and not w[10] and 0 < w[13] < 1200000 and w[17] and w[18:20] == (0, 3)
               and w[24:30] == (0, w[17], 0, 2, 0x015E4000, 2)
               and w[31:36] == (0, 0x32475845, 1, 0x454C4601, 1), 'LCDFAT 状态或绑定错误')
        g = w[64:127]
        result = _window(g) if g[0] == 0x33574649 else _usb(g, False)
    for value in result.cpsr.values():
        _check(value is None or (value & 31 in MODES and (not result.low_byte or value <= 255)),
               'CPU 模式或 CPSR 位宽无效')
    return result


class InspectorPanel(QWidget):
    def __init__(self, parent=None):
        super().__init__(parent)
        layout = QVBoxLayout(self)
        self._before = self._after = None
        buttons = QHBoxLayout()
        button = QPushButton('打开报告 A…')
        button.clicked.connect(lambda: self._choose(False))
        buttons.addWidget(button)
        self.compare = QPushButton('对比报告 B…')
        self.compare.setEnabled(False)
        self.compare.clicked.connect(lambda: self._choose(True))
        buttons.addWidget(self.compare)
        layout.addLayout(buttons)
        hint = QLabel('离线快照 · 非实时寄存器。已确认仅指字段已采样。仅检查报告结构和补和，未核对构建清单。')
        hint.setWordWrap(True)
        layout.addWidget(hint)
        self.source = QLabel('B619 / R0 / IRQ WINDOW / USB HOSTED')
        self.source.setTextFormat(Qt.TextFormat.PlainText)
        self.source.setWordWrap(True)
        layout.addWidget(self.source)
        self.query = QLineEdit()
        self.query.setClearButtonEnabled(True)
        self.query.setPlaceholderText('筛选：cpu irq clock dma stack confirmed changed')
        self.query.setToolTip('多组取并集，空格追加关键词。已确认 = 字段已采样（对比时两侧均有效）。\n'
                              '变化含有效性变化，位号从 0 起。例：时钟 变化 CTRL')
        self.query.textChanged.connect(self._refresh)
        layout.addWidget(self.query)
        self.view = QPlainTextEdit()
        self.view.setReadOnly(True)
        layout.addWidget(self.view, 1)

    def _choose(self, compare):
        name, _ = QFileDialog.getOpenFileName(self, '打开离线快照', '', '相机报告 (*.BIN *.bin)')
        if name:
            try:
                self.load_report(Path(name), compare)
            except (ValueError, OSError) as exc:
                self.source.setText(f'{self.source.text()} · 读取失败：{exc}')

    def _refresh(self):
        if self._before is None:
            self.view.clear()
        elif self._after is None:
            self.view.setPlainText(self._before.render(self.query.text()))
        else:
            self.view.setPlainText(diff_snapshots(self._before, self._after, self.query.text()))

    def load_report(self, path: Path, compare: bool = False):
        self._after = None
        if compare:
            _check(self._before is not None, '请先打开报告 A')
            self.source.setText(self._name)
            self.source.setToolTip(self._path)
        else:
            self._before = None
            self.compare.setEnabled(False)
            self.source.setText('未载入有效快照')
            self.source.setToolTip('')
        self._refresh()
        with Path(path).open('rb') as stream:
            report = decode_snapshot(stream.read(713))
        if compare:
            text = diff_snapshots(self._before, report, self.query.text())
            self._after = report
            self.source.setText(f'{self._name} → B: {Path(path).name}')
            self.source.setToolTip(f'{self._path}\nB: {path}')
            self.view.setPlainText(text)
        else:
            self._before = report
            self._name = f'A: {Path(path).name}'
            self._path = f'A: {path}'
            self.source.setText(self._name)
            self.source.setToolTip(self._path)
            self.compare.setEnabled(True)
            self._refresh()

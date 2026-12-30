"""RC1 JSONL observations and independent P1-A card reports."""
import json
import re
import struct
from datetime import datetime
from pathlib import Path

from PySide6.QtCore import QStandardPaths, Qt, Slot
from PySide6.QtWidgets import (
    QComboBox, QFileDialog, QHBoxLayout, QLabel, QMessageBox, QPlainTextEdit,
    QPushButton, QVBoxLayout, QWidget,
)


# (CRC, length) labels from the RC1 card reports, not device authentication.
SAMPLES = {
    (0x5996695B, 1164): ('HELLO', 42),
    (0xCE18338A, 1216): ('TIMER', 3),
    (0x745E4DE5, 41148): ('LOGGER', 0),
}


def decode_report(data: bytes) -> dict:
    if len(data) != 512:
        raise ValueError('LCDFAT 报告须为 512 字节')
    w = struct.unpack('<128I', data)
    if sum(w) & 0xffffffff:
        raise ValueError('报告校验和错误')
    if (w[0], w[1], w[4]) != (0x54414644, 1, 0x50314101):
        raise ValueError('非 RC1 P1-A 报告')
    sample, expected = SAMPLES.get((w[16], w[17]), ('未知样本', None))
    result = struct.unpack_from('<i', data, 34 * 4)[0]
    ok = (w[32] == 0x32475845 and not any((w[2], w[3], w[10], w[26]))
          and w[33] == w[35] == 1 and result == expected)
    return dict(sample=sample, crc=w[16], size=w[17], loader=w[2], restore=w[3],
                io=w[10], image=w[26], marker=w[32], entered=w[33], result=result,
                expected=expected, guards=w[35], normal_return=ok)


def read_jsonl(path: Path) -> list[dict]:
    events = []
    with path.open('rb') as source:
        for n, line in enumerate(source, 1):
            if not line.strip():
                continue
            try:
                event = json.loads(line.decode('utf-8-sig'))
            except (ValueError, RecursionError) as exc:
                raise ValueError(f'第 {n} 行 JSON 格式错误') from exc
            if not isinstance(event, dict) or not isinstance(event.get('event'), str):
                raise ValueError(f'第 {n} 行缺少事件名')
            events.append(event)
    return events


def level(event: dict) -> str:
    if event['event'] == 'error':
        return 'E'
    match = re.match(r'([AEWIDV])/', str(event.get('text', '')))
    return match[1] if match else '事件'


def format_event(event: dict) -> str:
    details = ' '.join(f'{k}={v}' for k, v in event.items()
                       if k not in ('event', 't_ms', 'text'))
    stamp = str(event.get('t_ms', '—'))
    return f"{stamp:>7} ms  {event['event']}  {details}  {event.get('text', '')}"


class LogPanel(QWidget):
    def __init__(self, parent=None, *, archive_dir=None):
        super().__init__(parent)
        self.archive_dir = (Path(archive_dir) if archive_dir is not None else
                            Path(QStandardPaths.writableLocation(
                                QStandardPaths.StandardLocation.AppLocalDataLocation)) / 'logs')
        self._stream = None
        self._live = False
        self.events = []
        layout = QVBoxLayout(self)
        bar = QHBoxLayout()
        self.open_log = QPushButton('载入 JSONL')
        self.open_log.clicked.connect(lambda: self._choose(False))
        report_button = QPushButton('核对 LCDFAT 报告')
        report_button.clicked.connect(lambda: self._choose(True))
        self.filter = QComboBox()
        self.filter.addItems(['全部', '事件', 'A', 'E', 'W', 'I', 'D', 'V'])
        self.filter.currentTextChanged.connect(self._refresh)
        bar.addWidget(self.open_log)
        bar.addWidget(report_button)
        bar.addStretch()
        bar.addWidget(QLabel('等级'))
        bar.addWidget(self.filter)
        layout.addLayout(bar)
        self.source = QLabel('实时日志自动归档至：' + str(self.archive_dir))
        self.delivery = QLabel('PC：等待数据')
        self.report = QLabel('卡端：未核对正常返回。断开或数据完成均不代表返回。')
        for label in (self.source, self.delivery, self.report):
            label.setTextFormat(Qt.TextFormat.PlainText)
            label.setWordWrap(True)
            label.setTextInteractionFlags(Qt.TextInteractionFlag.TextSelectableByMouse)
            layout.addWidget(label)
        self.view = QPlainTextEdit()
        self.view.setReadOnly(True)
        self.view.setLineWrapMode(QPlainTextEdit.LineWrapMode.NoWrap)
        layout.addWidget(self.view, 1)

    def _choose(self, report):
        pattern = 'LCDFAT (*.BIN *.bin)' if report else 'JSONL (*.jsonl)'
        name, _ = QFileDialog.getOpenFileName(self, '选择离线文件', '', pattern)
        if name:
            try:
                (self.load_report if report else self.load_jsonl)(Path(name))
            except (OSError, ValueError) as exc:
                QMessageBox.warning(self, '读取失败', str(exc))

    def load_report(self, path: Path):
        self.report.setText('卡端：报告未通过核对')
        with path.open('rb') as source:
            r = decode_report(source.read(513))
        state = '正常返回' if r['normal_return'] else '未确认正常返回'
        self.report.setText(
            f'卡端：{path.name} · {state}（独立报告，需人工确认同一轮）\n'
            '{sample}  CRC={crc:08X}  {size} B  加载={loader}  恢复={restore}  '
            'I/O={io}  镜像={image}  标记={marker:08X}  进入={entered}  '
            '返回值={result}（预期 {expected}）  保护区={guards}'.format(**r))

    def _reset(self):
        self.events.clear()
        self.view.clear()
        self.delivery.setText('PC：尚未确认数据完成')
        self.report.setText('卡端：未核对正常返回')
        self._next = 1
        self._session = None
        self._valid = False

    def _track(self, event):
        kind = event['event']
        if kind in ('ready', 'hello'):
            self._next = 1
            self._session = None
            self._valid = kind == 'hello' and event.get('identity') == 'LOGGER'
            self.delivery.setText('PC：尚未确认数据完成')
        elif kind == 'log':
            n = self._next
            tail = f'seq={n}' if n <= 1000 else 'done=1000 dropped=0'
            m = re.fullmatch(r'I/LOGGER +session=([0-9]+) (.*)', str(event.get('text')))
            if (not m or m[2] != tail or event.get('seq') != n
                    or self._session not in (None, m[1])):
                self._valid = False
            else:
                self._session = m[1]
            self._next += 1
            self.delivery.setText(f'PC：收到 {n} 条日志（含汇总）')
        elif kind == 'complete':
            valid = self._valid and self._next == 1002 and event.get('records') == 1000
            self.delivery.setText('PC：数据完成 · 1000 条，丢失 0' if valid else
                                  'PC：收到完成事件，但记录或汇总未通过核对')

    def _visible(self, event):
        return self.filter.currentText() in ('全部', level(event))

    def _refresh(self):
        self.view.setPlainText('\n'.join(format_event(e) for e in self.events if self._visible(e)))

    def load_jsonl(self, path: Path):
        if self._live:
            raise ValueError('请先停止实时观察')
        events = read_jsonl(path)
        self._reset()
        self.events = events
        for event in events:
            self._track(event)
        self.source.setText(f'离线：{path} · {len(events)} 个事件')
        self._refresh()

    @Slot()
    def stop_archive(self):
        self._live = False
        self.open_log.setEnabled(True)
        self._close_stream()

    def _close_stream(self):
        stream, self._stream = self._stream, None
        if stream:
            try:
                stream.close()
            except OSError as exc:
                self.source.setText(f'归档关闭失败：{exc}')

    @Slot(dict)
    def append_event(self, event: dict):
        try:
            if not self._live or event['event'] == 'ready':
                self._close_stream()
                self._reset()
                self._live = True
                self.open_log.setEnabled(False)
                self.archive_dir.mkdir(parents=True, exist_ok=True)
                path = self.archive_dir / datetime.now().strftime('logger-%Y%m%d-%H%M%S-%f.jsonl')
                self._stream = path.open('x', encoding='utf-8', buffering=1)
                self.source.setText(f'实时归档：{path}')
            if self._stream:
                self._stream.write(json.dumps(event, ensure_ascii=False) + '\n')
        except OSError as exc:
            self._close_stream()
            self.source.setText(f'归档失败，仅内存显示：{exc}')
        self.events.append(event.copy())
        self._track(event)
        if self._visible(event):
            self.view.appendPlainText(format_event(event))
        if event['event'] in ('disconnected', 'stopped', 'error'):
            self.stop_archive()

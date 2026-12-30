"""Read-only review of Alpha 3 JSONL. No device or DLL is opened."""
import json
import re
from pathlib import Path

from PySide6.QtCore import Qt
from PySide6.QtWidgets import (
    QAbstractItemView, QFileDialog, QHeaderView, QLabel, QPushButton,
    QTableWidget, QTableWidgetItem, QVBoxLayout, QWidget,
)

from . import verify_session


def _unique(pairs):
    row = dict(pairs)
    if len(row) != len(pairs):
        raise ValueError('重复字段')
    return row


def _rows(path):
    rows = []
    with path.open('rb') as stream:
        while raw := stream.readline(4097):
            if len(raw) > 4096 or len(rows) >= 10000:
                raise ValueError('超出限制（每行 4096 字节，最多 10000 行）')
            try:
                row = json.loads(raw.decode('utf-8'), object_pairs_hook=_unique)
                if not isinstance(row, dict) or not isinstance(row.get('event'), str):
                    raise ValueError('缺少事件对象')
                if any(type(v) not in (str, int, bool) for v in row.values()):
                    raise ValueError('字段类型错误')
            except (ValueError, RecursionError) as exc:
                raise ValueError(f'第 {len(rows)+1} 行：{exc}') from exc
            rows.append(row)
    if not rows:
        raise ValueError('空报告')
    return rows


def _single(rows):
    status = {'build', 'hit', 'state', 'result', 'point', 'line', 'watch', 'elapsed_ms'}
    fields = {'snapshot': status, 'ack': status | {'command'},
              'fixed': {'number','result','sha256'},
              'ram4': {'state','ms','rounds','page','bad','want','got','size','block'},
              'readback': {'size', 'sha256'}, 'application_pass': {'return_verified'}}
    for i, row in enumerate(rows):
        kind = row['event']
        if kind not in fields or row.keys() != fields[kind] | {'event', 'host_ms', 'session'}:
            raise ValueError(f'第 {i+1} 行：事件或字段不匹配')
        for key in row.keys() - {'event', 'command', 'sha256', 'return_verified'}:
            if type(row[key]) is not int or not 0 <= row[key] < 2**32:
                raise ValueError(f'第 {i+1} 行：{key} 非 uint32')
        if kind == 'ack' and (not i or rows[i-1]['event'] != 'snapshot' or any(
                row[k] != rows[i-1][k] for k in ('point', 'line', 'watch', 'result'))):
            raise ValueError(f'第 {i+1} 行：确认与快照不符')
    result = verify_session.verify(rows, hold=300)
    summary = (f"single03 · 应用记录 {result['status']} · 实机来源未证 · 返回未验证 · 300 秒门槛\n"
               f"会话 {result['session']:08X} · 快照 {result['snapshots']} · "
               f"回读 {result['readbacks']} · 动作 {result['actions']} · "
               f"主机 / 设备跨度 {result['host_span_ms']} / {result['device_span_ms']} ms · "
               f"最大事件间隔 {result['max_event_gap_ms']} ms")
    if rows[0]['build']==0x05000001:
        summary=summary.replace('single03','SD05 · 固定自测')+f" · 驻留 {result['ram_rounds']} 轮"
    if rows[0]['build']==0x04000001:
        summary=summary.replace('single03','RAM4')+f" · 驻留 {result['ram_ms']} ms / {result['ram_rounds']} 轮"
    return summary, result['status'] == 'PASS'


def _connected(rows):
    # Only the two single-slot traces emitted by check_connected.py. The host
    # library can be rebuilt; its reported digest is metadata, not provenance.
    ro = rows[0]['event'] == 'fixture_prepared'
    if len(rows) != 10:
        raise ValueError('connected03 应为 10 条事件')
    library = rows[int(ro)].get('library_sha256')
    if not isinstance(library, str) or not re.fullmatch('[0-9a-f]{64}', library):
        raise ValueError('主机库摘要格式错误')
    expected = [dict(event='fixture_prepared', write_protected=True)] if ro else []
    expected.append(dict(event='hello', identity='YL02', seq=1, library_sha256=library))
    images = [
        ('RAM', 'hello', 1164, 42, '8b2d9f3b972e87f8a6d6822254e46431a9757537ac601ed6d7c25fec25df6edb'),
        ('SD', 'timer', 1216, 3, 'fee1cbb17d538e910b35b8ab284f5b79b9361d6c48cc84ebd4a86c158270ae33'),
    ]
    for dest, image, *_ in images:
        if not ro or dest == 'RAM':
            expected.append(dict(event='upload_verified', dest=dest, image=image,
                                 seq=23 if dest == 'RAM' else 45))
    seq = 23 if ro else 45
    for dest, image, size, value, digest in images:
        seq += 10
        expected.append(dict(event='arm_verified', dest=dest, image=image, size=size,
                             verified_return=value, sha256=digest, seq=seq))
        expected.append(dict(event='modified_copy_rejected', dest=dest, image=image,
                             slot_untouched=True))
    expected.append(dict(event='invalidated_then_recovered', dest='RAM', seq=seq+26))
    if ro:
        expected.append(dict(event='readonly_verified', seq=80, write_calls=0))
    else:
        expected.append(dict(event='rollback_verified', dest='SD', preserved='timer', seq=104))
    expected.append(dict(event='pass', requests=80 if ro else 104, clean_unmount=True))
    for i, (row, want) in enumerate(zip(rows, expected, strict=True), 1):
        if row != want or any(type(row[k]) is not type(v) for k, v in want.items()):
            raise ValueError(f'第 {i} 行：与模型事件 {want["event"]} 不符')
    mode = 'SD 预置后只读，写调用 0' if ro else 'SD 回滚保留 timer'
    return (f'connected03{"-ro" if ro else ""} · 离线模拟记录 PASS · {mode}\n'
            f'请求 {rows[-1]["requests"]} · ARM 模拟返回 hello=42 / timer=3 · '
            'RAM 失效后重传 · 正常卸载'), True


class EvidencePanel(QWidget):
    def __init__(self, parent=None):
        super().__init__(parent)
        layout = QVBoxLayout(self)
        button = QPushButton('打开离线报告…')
        button.clicked.connect(self._choose)
        layout.addWidget(button, alignment=Qt.AlignmentFlag.AlignLeft)
        self.summary = QLabel('请选择 single03 或 connected03 JSONL 报告')
        self.summary.setTextFormat(Qt.TextFormat.PlainText)
        self.summary.setWordWrap(True)
        layout.addWidget(self.summary)
        note = QLabel('仅核对记录内部一致性。实机来源未证；应用结束或模拟返回均不证明相机已实际恢复，需另行验证。')
        note.setWordWrap(True)
        layout.addWidget(note)
        self.table = QTableWidget(0, 4)
        self.table.setHorizontalHeaderLabels(['主机 ms', '设备 ms / 序号', '事件', '详情'])
        self.table.setEditTriggers(QAbstractItemView.EditTrigger.NoEditTriggers)
        self.table.setSelectionBehavior(QAbstractItemView.SelectionBehavior.SelectRows)
        self.table.setAlternatingRowColors(True)
        header = self.table.horizontalHeader()
        header.setSectionResizeMode(2, QHeaderView.ResizeMode.ResizeToContents)
        header.setStretchLastSection(True)
        layout.addWidget(self.table)

    def _choose(self):
        path, _ = QFileDialog.getOpenFileName(self, '打开离线报告', '', 'JSONL (*.jsonl)')
        if path:
            self.load_report(Path(path))

    def load_report(self, path: Path) -> bool:
        self.table.setRowCount(0)
        self.summary.setToolTip(str(path))
        try:
            rows = _rows(path)
            summary, passed = (_single if rows[0]['event'] == 'snapshot' else _connected)(rows)
        except (OSError, ValueError) as exc:
            self.summary.setText(f'报告未通过：{exc}')
            return False
        self.summary.setText(summary)
        self.table.setRowCount(len(rows))
        for i, row in enumerate(rows):
            detail = ' · '.join(f'{k}={v}' for k, v in row.items()
                                if k not in ('host_ms', 'elapsed_ms', 'seq', 'event', 'session'))
            values = (row.get('host_ms', '—'), row.get('elapsed_ms', row.get('seq', '—')),
                      row['event'], detail)
            for col, value in enumerate(values):
                item = QTableWidgetItem(str(value))
                item.setToolTip(str(value))
                self.table.setItem(i, col, item)
        return passed

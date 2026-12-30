"""Cooperative DBG2 debugging; the GUI never opens or reads the port."""

import json
from collections import deque
from dataclasses import asdict
from datetime import datetime
from queue import Empty, Queue
from threading import Event

from PySide6.QtCore import QIODevice, QSaveFile, QThread, Qt, Signal, Slot
from PySide6.QtGui import QKeySequence, QShortcut
from PySide6.QtWidgets import (
    QFileDialog, QFormLayout, QHBoxLayout, QLabel, QPlainTextEdit, QPushButton,
    QSizePolicy, QVBoxLayout, QWidget,
)
from serial.tools.list_ports import comports

from .debug_client import DONE, EXITING, FAULT, PAUSED, RUNNING, DebugClient
from .transport import USB_ID


_STATES = {RUNNING: '运行中', PAUSED: '已暂停', DONE: '已完成', FAULT: '异常', EXITING: '正在退出'}
_FINAL = (DONE, FAULT, EXITING)
_LIMIT = 2000
_ACTIONS = {'resume': '继续', 'step': '下一点', 'finish': '结束'}


class _Session(QThread):
    residency = Signal(object)
    snapshot = Signal(object, bool, bool, str, object)

    def __init__(self, parent, client):
        super().__init__(parent)
        self.client = client
        self.commands = Queue()
        self.stop = Event()
        self.error = ''
        self.timeout = False
        self.last = None

    def run(self):
        try:
            ports = [p.device for p in comports() if (p.vid, p.pid) == USB_ID]
            if len(ports) != 1:
                raise ValueError(f'找到 {len(ports)} 个匹配串口，请只接入一台 DBG2 设备。')
            if self.stop.is_set():
                return
            if self.client is None:
                self.client = DebugClient(ports[0])
                self.last = self.client.connect()
            else:
                self.client.port = ports[0]
                self.last = self.client.reconnect()
            client = self.client
            actions = {'resume': client.resume, 'step': client.step, 'finish': client.finish}
            reply = ''
            while True:
                if self.last.build in (0x04000001,0x05000001) and self.last.state == PAUSED:
                    self.residency.emit(client.residency())
                self.snapshot.emit(self.last, client.can_act, client.can_finish, reply,
                                   getattr(client, 'elapsed_ms', None))
                if self.last.state in _FINAL or self.stop.is_set():
                    return
                try:
                    request = self.commands.get(timeout=0.25)
                except Empty:
                    request = None
                if self.stop.is_set():
                    return
                if request is None:
                    reply = ''
                    self.last = client.query()
                else:
                    # A poll may have advanced the device since the click.
                    action, identity = request
                    reply = 'stale'
                    if self.last.identity == identity and self.last.state == PAUSED:
                        if action in ('ram_start','ram_stop'):
                            self.residency.emit(client.residency(0x34 if action=='ram_start' else 0x36))
                            self.last = client.query()
                        else:
                            self.last = actions[action]()
                        reply = 'confirmed'
        except Exception as exc:
            self.error = str(exc) or type(exc).__name__
            self.timeout = isinstance(exc, TimeoutError) or any(
                word in self.error.lower() for word in ('timed out', 'timeout', '超时'))
        finally:
            if self.client is not None:
                try:
                    self.client.close()
                except Exception as exc:
                    self.error = f'{self.error} 关闭串口失败：{exc}'


class DebugPanel(QWidget):
    busy_changed = Signal(bool)

    def __init__(self, parent=None):
        super().__init__(parent)
        self._worker = self._client = self._identity = self._state = None
        self._available = True
        self._pending = False
        self.events = deque(maxlen=_LIMIT)
        self._last_status = None
        layout = QVBoxLayout(self)
        header = QHBoxLayout()
        self.connect_button = QPushButton('连接调试')
        self.connect_button.clicked.connect(self._toggle)
        self.connection = QLabel('DBG2 · 未连接')
        header.addWidget(self.connect_button)
        header.addWidget(self.connection, 1)
        layout.addLayout(header)
        row = QHBoxLayout()
        self.buttons = {}
        for action, title, key in [('resume', '继续', 'F5'), ('step', '下一点', 'F10'),
                                   ('finish', '结束', 'Shift+F5')]:
            button = QPushButton(f'{title}  {key}')
            button.setEnabled(False)
            button.clicked.connect(lambda checked=False, name=action: self._send(name))
            shortcut = QShortcut(QKeySequence(key), button)
            shortcut.setAutoRepeat(False)
            shortcut.activated.connect(button.click)
            self.buttons[action] = button
            row.addWidget(button)
        layout.addLayout(row)
        form = QFormLayout()
        self.values = {}
        for field, title in [('state', '程序状态'), ('session', '构建 / 会话'), ('point', '检查点 / 源码行'),
                             ('hit', '命中次数'), ('seen', '本机首次观察该命中'),
                             ('elapsed', '设备时间（含暂停）'),
                             ('exchange', '最近通信耗时'),
                             ('watch', '变量 · WATCH_U32'), ('result', '返回值 / 异常码')]:
            value = QLabel('—')
            value.setTextInteractionFlags(Qt.TextInteractionFlag.TextSelectableByMouse)
            self.values[field] = value
            form.addRow(title, value)
        layout.addLayout(form)
        self.ram = QLabel('RAM4 · 仅驻留候选支持')
        self.ram.setWordWrap(True)
        self.ram_button = QPushButton('开始驻留')
        self.ram_button.setEnabled(False)
        self.ram_button.clicked.connect(self._ram_request)
        self.ram_state = None
        ram_row = QHBoxLayout()
        ram_row.addWidget(self.ram,1)
        ram_row.addWidget(self.ram_button)
        layout.addLayout(ram_row)
        self.detail = QLabel('仅连接 DBG2。下一点运行到下一个协作检查点，不是指令单步。')
        self.detail.setTextFormat(Qt.TextFormat.PlainText)
        self.detail.setWordWrap(True)
        self.detail.setSizePolicy(QSizePolicy.Policy.Ignored, QSizePolicy.Policy.Preferred)
        layout.addWidget(self.detail)
        toolbar = QHBoxLayout()
        toolbar.addWidget(QLabel(f'会话时间线 · 最近 {_LIMIT} 条变化'), 1)
        self.save_button = QPushButton('保存 JSONL')
        self.save_button.setEnabled(False)
        self.save_button.clicked.connect(self._save)
        toolbar.addWidget(self.save_button)
        layout.addLayout(toolbar)
        self.timeline = QPlainTextEdit()
        self.timeline.setReadOnly(True)
        self.timeline.setMaximumBlockCount(_LIMIT)
        self.timeline.setSizePolicy(QSizePolicy.Policy.Ignored, QSizePolicy.Policy.Expanding)
        layout.addWidget(self.timeline, 1)
        self.save_status = QLabel()
        self.save_status.setTextFormat(Qt.TextFormat.PlainText)
        self.save_status.setWordWrap(True)
        self.save_status.setSizePolicy(QSizePolicy.Policy.Ignored, QSizePolicy.Policy.Preferred)
        layout.addWidget(self.save_status)

    def _record(self, event, message, status=None, exchange_ms=None):
        now = datetime.now().astimezone().isoformat(timespec='milliseconds')
        entry = dict(time=now, event=event, message=message, exchange_ms=exchange_ms)
        text = f'{now[11:23]}  {message}'
        if status is not None:
            entry.update(asdict(status))
            if status.state not in (DONE, FAULT):
                entry['result'] = None
            text += (f' · {status.build:08X}/{status.session:08X} #{status.hit}'
                     f' 点 {status.point} 行 {status.line} · WATCH {status.watch}'
                     f' (0x{status.watch:08X}) · 设备 {status.elapsed_ms} ms')
        if exchange_ms is not None:
            text += f' · 通信 {exchange_ms:.1f} ms'
        self.events.append(entry)
        self.timeline.appendPlainText(' '.join(text.splitlines()))
        self.save_button.setEnabled(True)

    @Slot()
    def _save(self):
        path, _ = QFileDialog.getSaveFileName(self, '保存会话时间线',
                                             datetime.now().strftime('DBG2-%Y%m%d-%H%M%S.jsonl'),
                                             'JSON Lines (*.jsonl)')
        if not path:
            return
        data = ''.join(json.dumps(e, ensure_ascii=False) + '\n' for e in self.events).encode()
        output = QSaveFile(path)
        if (not output.open(QIODevice.OpenModeFlag.WriteOnly) or output.write(data) != len(data)
                or not output.commit()):
            self.save_status.setText(f'保存失败：{output.errorString()}')
        else:
            self.save_status.setText(f'已保存 {len(self.events)} 条：{path}')

    def is_busy(self):
        return self._worker is not None

    def set_available(self, available):
        self._available = available
        if not self.is_busy():
            self.connect_button.setEnabled(available)

    @Slot()
    def _toggle(self):
        if self.is_busy():
            self.request_stop()
            return
        if not self._available or not self.isEnabled():
            return
        for label in self.values.values():
            label.setText('—')
        self._identity = None
        self._last_status = None
        self._record('connect', '重新连接' if self._client else '连接调试')
        self._pending = False
        self.connection.setText('DBG2 · 连接中…')
        self.detail.setText('正在核对设备并查询状态…')
        self.connect_button.setText('断开连接')
        self._worker = _Session(self, self._client)
        self.ram_state = None
        self.ram.setText('RAM4 · 等待识别')
        self._worker.residency.connect(self._ram_update)
        self._worker.snapshot.connect(self._snapshot)
        self._worker.finished.connect(self._finished)
        self._worker.start()
        self.busy_changed.emit(True)

    def _ram_request(self):
        if not self.is_busy() or self._pending or self.ram_state not in (0,1):
            return
        action = 'ram_stop' if self.ram_state else 'ram_start'
        self._pending = action
        self._controls()
        self._worker.commands.put((action,self._identity))

    @Slot(object)
    def _ram_update(self, values):
        if not self.is_busy() or self.sender() is not self._worker:
            return
        state,ms,rounds,page,offset,want,got,size,page_size = values
        text = f'8 KiB · {("就绪","检测中","通过","失败","已停止")[state]} · {ms/1000:.1f}s · {rounds} 轮 · 页 {page}'
        if offset != 0xffffffff:
            text += f' · +0x{offset:X} 预期 {want:08X} 实际 {got:08X}'
        if self.ram_state != state or rounds != getattr(self,'_round',None):
            self._record('ram',text)
            self.events[-1]['ram4'] = list(values)
        self._round = rounds
        self.ram_state = state
        self.ram.setText(text)
        self.ram_button.setText('停止驻留' if state==1 else '开始驻留')

    def _controls(self, act=False, finish=False):
        self.ram_button.setEnabled(act and self.ram_state in (0,1))
        if self.ram_state == 1:
            act = finish = False
        self.buttons['resume'].setEnabled(act)
        self.buttons['step'].setEnabled(act)
        self.buttons['finish'].setEnabled(finish)

    def _send(self, action):
        if not self.is_busy() or self._pending or not self.buttons[action].isEnabled():
            return
        self._pending = action
        self._record('request', f'{_ACTIONS[action]} · 等待确认')
        self._controls()
        self.detail.setText('等待设备确认…')
        self._worker.commands.put((action, self._identity))

    @Slot(object, bool, bool, str, object)
    def _snapshot(self, status, act, finish, reply, exchange_ms):
        if not self.is_busy() or self.sender() is not self._worker or self._worker.stop.is_set():
            return
        self.connection.setText(f'DBG2 · {self._worker.client.port} 已连接')
        changed = self._identity != status.identity or self._state != status.state
        if reply and self._pending:
            note = '未发送，检查点已变化' if reply == 'stale' else '已收到设备应答'
            self._record(reply, f'{_ACTIONS.get(self._pending,self._pending)} · {note}',
                         exchange_ms=exchange_ms if reply == 'confirmed' else None)
        self._render(status, exchange_ms)
        if self._pending and not reply:
            return
        self._pending = False
        paused = status.state == PAUSED
        self._controls(paused and act, paused and finish)
        if reply == 'stale':
            self.detail.setText('检查点已变化，未发送操作。请核对当前状态。')
        elif not changed and not reply:
            return
        elif paused:
            self.detail.setText('已暂停，可继续、运行至下一检查点或结束。' if act else '等待新的命中，不重复发送动作。')
        elif status.state == RUNNING:
            self.detail.setText('等待下一次命中或返回。断开连接不会发送结束指令。')

    def _render(self, s, exchange_ms):
        previous = self._last_status
        if (previous is None or previous.identity != s.identity or previous.state != s.state
                or (previous.point, previous.line, previous.watch) != (s.point, s.line, s.watch)):
            message = _STATES[s.state]
            if previous and previous.state != s.state:
                message = f'{_STATES[previous.state]} → {message}'
            if s.state == DONE:
                message += f' · 返回值 {s.result}'
            elif s.state == FAULT:
                message += f' · 异常码 {s.result}，未证实正常返回'
            elif s.state == EXITING:
                message += ' · 未证实程序返回'
            self._record('status', message, s, exchange_ms)
        self._last_status = s
        if s.build not in (0x04000001,0x05000001):
            self.ram.setText('当前镜像不支持 RAM4')
        self.values['exchange'].setText('—' if exchange_ms is None else f'{exchange_ms:.1f} ms')
        if self._identity != s.identity:
            self.values['seen'].setText(datetime.now().strftime('%H:%M:%S.%f')[:-3])
        self._identity = s.identity
        self._state = s.state
        self.values['state'].setText(_STATES[s.state])
        self.values['session'].setText(f'{s.build:08X} / {s.session:08X}')
        self.values['point'].setText(f'{s.point} / {s.line}')
        self.values['hit'].setText(str(s.hit))
        self.values['elapsed'].setText(f'{s.elapsed_ms} ms')
        self.values['watch'].setText(f'{s.watch}  (0x{s.watch:08X})')
        self.values['result'].setText(str(s.result) if s.state in (DONE, FAULT) else '—')

    @Slot()
    def _finished(self):
        if self.is_busy() and self.sender() is self._worker:
            self._release()

    def _release(self):
        worker = self._worker
        self._client = worker.client
        self._worker = None
        worker.deleteLater()
        self._controls()
        self.connect_button.setEnabled(self._available)
        self.connect_button.setText('重新连接')
        self.connection.setText('DBG2 · 已断开')
        if worker.last and worker.last.state in _FINAL:
            self._render(worker.last, getattr(worker.client, 'elapsed_ms', None))
            message = {EXITING: '设备已确认退出请求，未证实程序返回。',
                       DONE: f'程序已完成，返回值 {worker.last.result}。',
                       FAULT: f'程序异常，异常码 {worker.last.result}，未证实正常返回。'}[worker.last.state]
            if worker.error:
                self._record('error', worker.error)
        else:
            reason = '通信超时' if worker.timeout else '连接已断开'
            self.values['state'].setText(f'{reason} · 结果未知')
            message = f'{reason}，结果未知，未证实程序返回。上方仅为最后快照，重连只查询状态。'
            duration = getattr(worker.client, 'elapsed_ms', None) if worker.timeout else None
            if duration is not None:
                self.values['exchange'].setText(f'{duration:.1f} ms')
            self._record('timeout' if worker.timeout else 'disconnect',
                         f'{message} {worker.error}'.strip(), exchange_ms=duration)
        self.detail.setText(f'{message} {worker.error}'.strip())
        self.busy_changed.emit(False)

    def request_stop(self):
        if self.is_busy():
            self._controls()
            self.connect_button.setEnabled(False)
            self.connection.setText('DBG2 · 断开中…')
            self._worker.stop.set()
            self._worker.commands.put(None)

    def shutdown(self):
        if self.is_busy():
            self.request_stop()
            self._worker.wait()
            self._release()

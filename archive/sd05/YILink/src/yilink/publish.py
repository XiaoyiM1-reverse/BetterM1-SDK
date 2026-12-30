"""Explicit YL02 transfers. A single worker owns the serial port until close."""

from contextlib import closing
from hashlib import sha256
from pathlib import Path
from threading import Event
from time import monotonic

from PySide6.QtCore import QIODevice, QSaveFile, QThread, Signal, Slot
from PySide6.QtWidgets import (
    QComboBox, QFileDialog, QFormLayout, QHBoxLayout, QLabel, QLineEdit,
    QMessageBox, QPlainTextEdit, QProgressBar, QPushButton, QVBoxLayout, QWidget,
)
from serial import Serial
from serial.tools.list_ports import comports

from .transfer import Client, MAX_SIZE, RAM, SD
from .transport import USB_ID


class _Transfer(QThread):
    progress = Signal(int, int)
    message = Signal(str)

    def __init__(self, parent, path: Path, dest: int, upload: bool):
        super().__init__(parent)
        self.path = path
        self.dest = dest
        self.upload = upload
        self.stop = Event()
        self.summary = '传输中断'
        self.success = False
        self._upload_started = False
        self._next_update = 0.0

    def _report(self, done, total):
        # A fast device may acknowledge thousands of small chunks per second.
        now = monotonic()
        if done == total or now >= self._next_update:
            self.progress.emit(done, total)
            self._next_update = now + 0.05

    def _checkpoint(self):
        if self.stop.is_set():
            raise InterruptedError

    def _exchange(self) -> bytes:
        self._checkpoint()
        if self.upload:
            with self.path.open('rb') as source:
                data = source.read(MAX_SIZE + 1)
            if not 0 < len(data) <= MAX_SIZE:
                raise ValueError(f'镜像大小应为 1 至 {MAX_SIZE:,} B')
        names = [port.device for port in comports() if (port.vid, port.pid) == USB_ID]
        if len(names) != 1:
            raise ValueError(f'找到 {len(names)} 个 FFFE:0CDC 串口，请只接入一台 YL02 设备。')
        self._checkpoint()
        self.message.emit(f'{names[0]}  ·  正在核对 YL02 身份…')
        with closing(Serial(names[0], 115200, timeout=0.1, write_timeout=1)) as port:
            port.dtr = True
            client = Client(port, timeout=3.0, stopped=self.stop.is_set)
            if client.hello() != b'YL02':
                raise ValueError('需要 YL02 传输服务，RC1 不支持传输。')
            self._checkpoint()
            if self.upload:
                self.message.emit('已识别 YL02，正在上传并回读校验…')
                self._upload_started = True
                client.upload(data, self.dest, progress=self._report)
                return data
            self.message.emit('已识别 YL02，正在回读…')
            return client.download(self.dest, progress=self._report)

    def run(self):
        try:
            data = self._exchange()
            if not self.upload:
                self._checkpoint()
                output = QSaveFile(str(self.path))
                if not output.open(QIODevice.OpenModeFlag.WriteOnly):
                    raise OSError(output.errorString())
                if output.write(data) != len(data) or not output.commit():
                    raise OSError(output.errorString())
            self.message.emit(f'{len(data):,} B  ·  SHA-256\n{sha256(data).hexdigest()}')
            self.summary = '上传并回读校验通过' if self.upload else '已回读并保存'
            self.success = True
        except InterruptedError:
            self.summary = '已取消传输'
        except Exception as exc:
            self.summary = '传输失败'
            self.message.emit(str(exc) or type(exc).__name__)
        if self._upload_started and not self.success:
            self.message.emit('设备内容未确认，取消不会回滚已提交的数据。请重新回读核对。')


class PublishPanel(QWidget):
    busy_changed = Signal(bool)
    completed = Signal(bool, str)

    def __init__(self, parent=None):
        super().__init__(parent)
        self._worker = None
        layout = QVBoxLayout(self)
        hint = QLabel('YL02  ·  USB CDC  ·  FFFE:0CDC\n仅在操作时连接唯一设备。RC1 仅支持日志观察。')
        hint.setObjectName('meta')
        hint.setWordWrap(True)
        layout.addWidget(hint)
        form = QFormLayout()
        self.target = QComboBox()
        self.target.addItem('RAM  ·  临时镜像（ARM 默认 4 KiB）', RAM)
        self.target.addItem('SD  ·  开发镜像', SD)
        form.addRow('设备目标', self.target)
        self.source = QLineEdit()
        self.source.setPlaceholderText(f'选择上传文件，最多 {MAX_SIZE:,} B')
        self.browse = QPushButton('浏览…')
        self.browse.clicked.connect(self._browse)
        row = QHBoxLayout()
        row.addWidget(self.source)
        row.addWidget(self.browse)
        form.addRow('本地镜像', row)
        layout.addLayout(form)
        actions = QHBoxLayout()
        self.upload = QPushButton('上传并校验')
        self.upload.setObjectName('primary')
        self.upload.clicked.connect(self._upload)
        self.download = QPushButton('回读另存…')
        self.download.clicked.connect(self._download)
        self.stop = QPushButton('取消')
        self.stop.clicked.connect(self.cancel)
        self.stop.setEnabled(False)
        for button in (self.upload, self.download, self.stop):
            actions.addWidget(button)
        actions.addStretch()
        layout.addLayout(actions)
        self.bar = QProgressBar()
        self.bar.setValue(0)
        layout.addWidget(self.bar)
        self.result = QPlainTextEdit()
        self.result.setReadOnly(True)
        self.result.setPlaceholderText('传输记录与镜像摘要')
        self.result.setMaximumBlockCount(500)
        layout.addWidget(self.result, 1)

    @Slot()
    def _browse(self):
        name, _ = QFileDialog.getOpenFileName(self, '选择本地镜像')
        if name:
            self.source.setText(name)

    @Slot()
    def _upload(self):
        name = self.source.text().strip()
        if not name:
            self.source.setFocus()
            self.result.appendPlainText('请先选择上传文件。')
            return
        dest = self.target.currentData()
        if dest == SD and QMessageBox.question(
            self, '确认写入 SD', f'将此文件写入设备 SD 开发槽，可能替换现有镜像：\n{name}\n继续？',
            QMessageBox.StandardButton.Yes | QMessageBox.StandardButton.No,
            QMessageBox.StandardButton.No,
        ) != QMessageBox.StandardButton.Yes:
            return
        self._start(Path(name), dest, True)

    @Slot()
    def _download(self):
        dest = self.target.currentData()
        name, _ = QFileDialog.getSaveFileName(self, '回读镜像另存为', 'readback.bin')
        if name:
            self._start(Path(name), dest, False)

    def _start(self, path, dest, upload):
        if self.is_busy() or not self.isEnabled():
            return
        self.result.appendPlainText(f"{'上传' if upload else '回读'}  ·  {'RAM' if dest == RAM else 'SD'}  ·  {path}")
        self._worker = _Transfer(self, path, dest, upload)
        self._worker.progress.connect(self._progress)
        self._worker.message.connect(self.result.appendPlainText)
        self._worker.finished.connect(self._finished)
        self._set_busy(True)
        self._progress(0, 0)
        self._worker.start()

    def _set_busy(self, busy):
        for widget in (self.source, self.browse, self.target, self.upload, self.download):
            widget.setEnabled(not busy)
        self.stop.setEnabled(busy)
        self.busy_changed.emit(busy)

    @Slot(int, int)
    def _progress(self, done, total):
        if total and done == total and self._worker.upload:
            self.bar.setRange(0, 0)
            self.result.appendPlainText(f'已发送 {done:,} B，等待提交和回读校验。')
            return
        self.bar.setRange(0, total)
        self.bar.setValue(done)
        self.bar.setFormat('%v / %m B  ·  %p%' if total else f'{done:,} B')

    @Slot()
    def _finished(self):
        worker = self._worker
        worker.wait()
        self._worker = None
        worker.deleteLater()
        self.bar.setRange(0, 100)
        self.bar.setValue(100 if worker.success else 0)
        self.bar.setFormat(worker.summary)
        self.result.appendPlainText(worker.summary + '\n')
        self._set_busy(False)
        self.completed.emit(worker.success, worker.summary)

    def is_busy(self):
        return self._worker is not None

    @Slot()
    def cancel(self):
        if self._worker is not None:
            self._worker.stop.set()
            self.stop.setEnabled(False)

    def shutdown(self):
        self.cancel()
        if self._worker is not None:
            self._worker.wait()

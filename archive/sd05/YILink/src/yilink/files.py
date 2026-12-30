"""RC1 本地开发目录模拟。没有设备传输后端。"""

import hashlib
import os
from pathlib import Path
import re
import tempfile
from threading import Event
from typing import Callable

from PySide6.QtCore import QObject, QRunnable, QStandardPaths, Qt, QThreadPool, Signal, Slot
from PySide6.QtWidgets import (
    QFileDialog, QFormLayout, QHBoxLayout, QLabel, QLineEdit, QProgressBar,
    QPushButton, QVBoxLayout, QWidget,
)


CHUNK_SIZE = 256 * 1024
_RESERVED = re.compile(r'(CON|PRN|AUX|NUL|CONIN\$|CONOUT\$|(?:COM|LPT)[0-9¹²³])', re.I)


def _destination(root: Path, name: str) -> Path:
    # Also reject Windows drive/stream syntax when testing on POSIX.
    if (not name or name != name.strip() or name.endswith('.')
            or re.search(r'[\x00-\x1f<>:"/\\|?*]', name)
            or _RESERVED.fullmatch(name.partition('.')[0].rstrip())):
        raise ValueError('请输入单个有效文件名，勿包含路径或设备名')
    if not root.is_absolute() or root == root.parent or root.is_symlink() or os.path.isjunction(root):
        raise ValueError('模拟目录应为独立本地目录，禁止使用链接或盘符根目录')
    target = root / name
    if os.path.lexists(target):
        raise FileExistsError(f'目标已存在，请更换文件名：{name}')
    return target


def transfer(source: Path, root: Path, name: str, progress: Callable[[int], None],
             cancel: Event) -> str:
    """Copy into a private local directory. Return verified SHA-256 as hex."""
    target = _destination(root, name)
    if not source.is_file() or source.is_symlink():
        raise ValueError('请选择普通源文件')

    def check_cancel() -> None:
        if cancel.is_set():
            raise InterruptedError('已取消传输')

    check_cancel()
    root.mkdir(parents=True, exist_ok=True)
    sent, received = hashlib.sha256(), hashlib.sha256()
    last = -1
    with tempfile.TemporaryDirectory(prefix='.transfer-', dir=root) as staging:
        part = Path(staging) / 'data'
        with source.open('rb') as src, part.open('xb') as dst:
            size = os.fstat(src.fileno()).st_size
            for offset in range(0, size, CHUNK_SIZE):
                check_cancel()
                length = min(CHUNK_SIZE, size - offset)
                chunk = src.read(length)
                if len(chunk) != length:
                    raise OSError('传输期间源文件长度发生变化')
                dst.write(chunk)
                sent.update(chunk)
                percent = min(49, (offset + len(chunk)) * 50 // size)
                if percent != last:
                    progress(percent)
                    last = percent
            if src.read(1):
                raise OSError('传输期间源文件长度发生变化')
        progress(50)
        last = 50
        check_cancel()
        with part.open('rb') as reader:
            while chunk := reader.read(CHUNK_SIZE):
                check_cancel()
                received.update(chunk)
                percent = min(99, 50 + reader.tell() * 50 // max(size, 1))
                if percent != last:
                    progress(percent)
                    last = percent
        check_cancel()
        if sent.digest() != received.digest():
            raise OSError('回读 SHA-256 校验失败，未发布文件')
        # Both operations fail if another transfer claimed the name meanwhile.
        if os.name == 'nt':
            part.rename(target)
        else:
            os.link(part, target)
    progress(100)
    return received.hexdigest()


class _Signals(QObject):
    progress = Signal(int)
    finished = Signal(str)


class _Copy(QRunnable):
    def __init__(self, source: Path, root: Path, name: str):
        super().__init__()
        self.args = source, root, name
        self.signals = _Signals()
        self.cancel = Event()

    def run(self):
        try:
            digest = transfer(*self.args, self.signals.progress.emit, self.cancel)
            result = f'本地回读一致 · SHA-256\n{digest}'
        except InterruptedError:
            result = '已取消传输'
        except Exception as exc:
            result = f'本地传输失败：{exc}'
        self.signals.finished.emit(result)


class FilePanel(QWidget):
    def __init__(self, parent=None):
        super().__init__(parent)
        self._job: _Copy | None = None
        base = QStandardPaths.writableLocation(QStandardPaths.StandardLocation.AppLocalDataLocation)
        self._root = Path(base) / 'development'
        layout = QVBoxLayout(self)
        layout.addWidget(QLabel('本地开发目录模拟 · RC1 不支持实卡，不与设备通信'))
        form = QFormLayout()
        folder = QLabel(str(self._root))
        folder.setWordWrap(True)
        folder.setTextInteractionFlags(Qt.TextInteractionFlag.TextSelectableByMouse)
        form.addRow('模拟目录', folder)
        row = QHBoxLayout()
        self.source = QLineEdit()
        self.source.setReadOnly(True)
        self.browse = QPushButton('选择文件…')
        self.browse.clicked.connect(self._choose)
        row.addWidget(self.source)
        row.addWidget(self.browse)
        form.addRow('本地源文件', row)
        self.name = QLineEdit()
        self.name.setPlaceholderText('仅文件名，不覆盖同名文件')
        form.addRow('目标文件名', self.name)
        layout.addLayout(form)
        actions = QHBoxLayout()
        self.start = QPushButton('复制并回读校验')
        self.start.clicked.connect(self._start)
        self.stop = QPushButton('取消')
        self.stop.clicked.connect(self.cancel)
        actions.addWidget(self.start)
        actions.addWidget(self.stop)
        actions.addStretch()
        layout.addLayout(actions)
        self.bar = QProgressBar()
        self.bar.setValue(0)
        layout.addWidget(self.bar)
        self._pool = QThreadPool(self)
        self.status = QLabel('请选择本地源文件。已有文件将保留。')
        self.status.setTextFormat(Qt.TextFormat.PlainText)
        self.status.setTextInteractionFlags(Qt.TextInteractionFlag.TextSelectableByMouse)
        self.status.setWordWrap(True)
        layout.addWidget(self.status)
        layout.addStretch()
        self._controls()

    def is_busy(self) -> bool:
        return self._job is not None

    def cancel(self):
        if self._job:
            self._job.cancel.set()
            self.stop.setEnabled(False)

    def shutdown(self):
        self.cancel()
        self._pool.waitForDone()

    def _controls(self):
        idle = not self.is_busy()
        self.browse.setEnabled(idle)
        self.name.setEnabled(idle)
        self.start.setEnabled(idle and bool(self.source.text()))
        self.stop.setEnabled(not idle)

    def _choose(self):
        path, _ = QFileDialog.getOpenFileName(self, '选择本地源文件')
        if path:
            self.source.setText(path)
            self.name.setText(Path(path).name)
            self._controls()

    def _start(self):
        if self.is_busy():
            return
        self.bar.setValue(0)
        self.status.setText('本地复制中…')
        self._job = _Copy(Path(self.source.text()), self._root, self.name.text())
        self._job.signals.progress.connect(self._progress)
        self._job.signals.finished.connect(self._finished)
        self._controls()
        self._pool.start(self._job)

    @Slot(int)
    def _progress(self, value):
        self.bar.setValue(value)
        if value == 50:
            self.status.setText('正在回读校验 SHA-256…')

    @Slot(str)
    def _finished(self, result):
        self.status.setText(result)
        self._job = None
        self._controls()

"""YILink desktop shell. Device discovery starts only on explicit request."""

import sys
from pathlib import Path
from threading import Event

from PySide6.QtCore import QSettings, QThread, QTimer, Qt, Signal, Slot
from PySide6.QtGui import QCloseEvent, QColor, QPalette
from PySide6.QtWidgets import (
    QApplication, QDockWidget, QFileDialog, QLabel, QMainWindow, QMenu, QMessageBox,
    QPushButton, QSizePolicy, QTabWidget, QToolBar, QToolButton, QWidget,
)

from . import __version__
from .crash import CrashPanel
from .files import FilePanel
from .images import ImagePanel
from .inspector import InspectorPanel
from .logs import LogPanel
from .publish import PublishPanel


class _Observer(QThread):
    received = Signal(object)

    def __init__(self, parent: QWidget):
        super().__init__(parent)
        # Unlike requestInterruption(), retain stops issued before run() starts.
        self.stop = Event()

    def run(self) -> None:
        try:
            from .transport import observe

            if not self.stop.is_set():
                observe(self.received.emit, self.stop.is_set)
        except Exception as exc:
            self.received.emit({"event": "error", "message": str(exc) or type(exc).__name__})


_STYLE = """
QWidget { color: #e0e5eb; font-size: 13px; }
QMainWindow, QToolBar, QStatusBar { background: #20242b; }
QMainWindow::separator { background: #171b21; width: 4px; height: 4px; }
QMainWindow::separator:hover { background: #579cd9; }
QToolBar { padding: 5px; spacing: 7px; border-bottom: 1px solid #39424e; }
QToolBar::separator { background: #404957; width: 1px; margin: 3px; }
QStatusBar { border-top: 1px solid #39424e; padding: 2px 6px; }
QStatusBar::item { border: none; }
QDockWidget::title { padding: 5px 9px; background: #303741; }
QLabel#brand { font: bold 16px 'Segoe UI'; color: #fafafa; }
QLabel#mark { background: #2369ad; color: white; font: bold 13px 'Segoe UI'; border-radius: 3px; }
QLabel#meta { color: #b0b4bd; font-size: 12px; }
QLabel#status { color: #c6cad2; font-weight: bold; }
QLabel#status[state='hello'], QLabel#status[state='complete'] { color: #84d6a6; }
QLabel#status[state='error'] { color: #ff9089; }
QTabWidget::pane { background: #292b2f; border: 1px solid #404247; }
QTabBar::tab { color: #b7bbc3; padding: 6px 10px; border-top: 2px solid transparent; }
QTabBar::tab:hover { color: white; }
QTabBar::tab:selected { background: #292b2f; color: white; border-top-color: #55aaff; }
QPushButton, QToolButton, QComboBox {
    background: #353c46; border: 1px solid #505966; border-radius: 3px; padding: 4px 9px;
}
QPushButton:hover, QToolButton:hover, QComboBox:hover { background: #42454c; }
QPushButton:pressed, QToolButton:checked { background: #25272b; }
QPushButton#observe:unchecked:enabled, QPushButton#primary:enabled { background: #1767ad; color: white; font-weight: bold; border-color: #2478c4; }
QPushButton#observe:unchecked:hover { background: #2177bd; }
QPushButton:disabled, QToolButton:disabled { background: #2a2b2e; color: #91959c; }
QPlainTextEdit, QTextEdit { font-family: 'Cascadia Mono', Consolas, monospace; }
QLineEdit, QTextEdit, QPlainTextEdit, QAbstractItemView, QAbstractSpinBox {
    background: #1b1c1f; alternate-background-color: #222428;
    border: 1px solid #42454c; border-radius: 2px; padding: 4px;
    selection-background-color: #264f78; selection-color: white; gridline-color: #33363b;
}
QLineEdit:focus, QPlainTextEdit:focus, QTextEdit:focus, QPushButton:focus { border-color: #479bea; }
QHeaderView::section { background: #323439; padding: 5px; border: none; color: #c6cad2; }
QGroupBox { border: 1px solid #42454c; border-radius: 3px; margin-top: 12px; padding-top: 9px; }
QGroupBox::title { subcontrol-origin: margin; left: 10px; padding: 0 5px; }
QProgressBar { background: #1c2026; border: 1px solid #414954; text-align: center; min-height: 18px; }
QProgressBar::chunk { background: #245f93; }
QMenu { background: #292f37; border: 1px solid #4f5862; }
QMenu::item { padding: 5px 25px; }
QMenu::item:selected { background: #264f78; }
"""


def _label(text: str, name: str) -> QLabel:
    label = QLabel(text)
    label.setObjectName(name)
    label.setTextFormat(Qt.TextFormat.PlainText)
    return label


class MainWindow(QMainWindow):
    def __init__(self):
        super().__init__()
        self.setWindowTitle("YILink · 设备工作台")
        self.resize(1180, 730)
        self._worker: _Observer | None = None
        self._closing = False
        self._terminal = False

        self.setStyleSheet(_STYLE)
        self._settings = QSettings('BetterM1', 'YILink')
        header = QToolBar('设备工具')
        header.setObjectName('devices')
        header.setMovable(False)
        header.toggleViewAction().setEnabled(False)
        self.addToolBar(header)
        mark = _label("YL", "mark")
        mark.setFixedSize(26, 26)
        mark.setAlignment(Qt.AlignmentFlag.AlignCenter)
        header.addWidget(mark)
        header.addWidget(_label("YILink", "brand"))
        header.addWidget(_label(__version__, "meta"))
        header.addSeparator()
        view = QToolButton()
        view.setText('视图')
        menu = QMenu(view)
        view.setMenu(menu)
        view.setPopupMode(QToolButton.ToolButtonPopupMode.InstantPopup)
        header.addWidget(view)
        self.verify_button = QPushButton("校验加载器")
        self.verify_button.setToolTip("离线核对 M1PLUS.BIN 的 SHA-256")
        self.verify_button.clicked.connect(self._verify_loader)
        header.addWidget(self.verify_button)
        spacer = QWidget()
        spacer.setSizePolicy(QSizePolicy.Policy.Expanding, QSizePolicy.Policy.Preferred)
        header.addWidget(spacer)
        self.status = _label('离线', 'status')
        header.addWidget(self.status)
        self.connect_button = QPushButton("开始观察")
        self.connect_button.setObjectName("observe")
        self.connect_button.setCheckable(True)
        self.connect_button.setToolTip('观察 RC1 LOGGER；与镜像传输互斥')
        self.connect_button.setMinimumSize(96, 27)
        self.connect_button.clicked.connect(self._toggle)
        header.addWidget(self.connect_button)
        self.setDockNestingEnabled(True)
        self.setTabPosition(Qt.DockWidgetArea.AllDockWidgetAreas, QTabWidget.TabPosition.North)
        self.logs = LogPanel()
        from .evidence import EvidencePanel
        self.evidence = EvidencePanel()
        self.workspace = QTabWidget()
        self.workspace.addTab(self.logs, '实时日志')
        from .sd_panel import SDPanel
        self.sd_panel=SDPanel()
        self.workspace.addTab(self.sd_panel, 'SD05 快照与自测')
        self.sd_panel.busy.connect(self._sd_busy)
        self.workspace.addTab(self.evidence, '会话验收')
        self.setCentralWidget(self.workspace)
        for index, label in enumerate(('实时日志', '会话验收')):
            action = menu.addAction(label)
            action.triggered.connect(lambda checked=False, i=index: self.workspace.setCurrentIndex(i))
        menu.addSeparator()
        self.publish = PublishPanel()
        self.publish.busy_changed.connect(self._transfer_busy)
        self.publish.completed.connect(self._transfer_done)
        self.files = FilePanel()
        self.images = ImagePanel()
        self.inspector = InspectorPanel()
        self.crash = CrashPanel()
        from .debug_panel import DebugPanel
        self.debug_panel = DebugPanel()
        self.debug_panel.busy_changed.connect(self._debug_busy)
        # Long development paths and archive names must not widen the whole window.
        for panel in (self.logs, self.files, self.images):
            for label in panel.findChildren(QLabel):
                if label.wordWrap():
                    label.setSizePolicy(QSizePolicy.Policy.Ignored, QSizePolicy.Policy.Preferred)
        self.docks = {}
        for name, title, panel in (
            ('publish', '串口传输', self.publish), ('debug02', '检查点', self.debug_panel),
            ('images', '镜像分析', self.images),
            ('inspector', '运行状态', self.inspector), ('crash', '崩溃定位', self.crash),
            ('files', '本地模拟', self.files),
        ):
            dock = QDockWidget(title, self)
            dock.setObjectName(name)
            dock.setWidget(panel)
            self.docks[name] = dock
            self.addDockWidget(Qt.DockWidgetArea.RightDockWidgetArea, dock)
            if name != 'publish':
                self.tabifyDockWidget(self.docks['publish'], dock)
            menu.addAction(dock.toggleViewAction())
        menu.addSeparator()
        menu.addAction('恢复默认布局', self._reset_layout)
        footer = self.statusBar()
        self.detail = _label("点击「开始观察」发现设备。离线校验无需连接。", "meta")
        self.detail.setWordWrap(True)
        self.detail.setTextInteractionFlags(Qt.TextInteractionFlag.TextSelectableByMouse)
        footer.addWidget(self.detail, 1)
        footer.addPermanentWidget(_label('USB CDC   /   RC1 LOGGER   ·   YL02', 'meta'))
        self.docks['publish'].raise_()
        self.resizeDocks([self.docks['publish']], [490], Qt.Orientation.Horizontal)
        self._default = self.saveState(2)
        if self._settings.contains('geometry'):
            self.restoreGeometry(self._settings.value('geometry'))
        if self._settings.contains('layout'):
            self.restoreState(self._settings.value('layout'), 2)
        header.show()
        QApplication.instance().aboutToQuit.connect(self._shutdown)

    @Slot()
    def _reset_layout(self):
        self.restoreState(self._default, 2)
        self.docks['publish'].raise_()
        self.resizeDocks([self.docks['publish']], [490], Qt.Orientation.Horizontal)

    @Slot(bool)
    def _sd_busy(self,busy):
        self.connect_button.setEnabled(not busy)
        self.publish.setEnabled(not busy)
        self.debug_panel.set_available(not busy)
        self.status.setText('SD05 验收中' if busy else '离线')
        self.detail.setText('SD05 快照与自测 · 进度和日志位置见中央面板')

    @Slot(bool)
    def _debug_busy(self, busy):
        self.sd_panel.setEnabled(not busy)
        self.publish.setEnabled(not busy)
        self.connect_button.setEnabled(not busy)
        self.status.setText('调试通道占用' if busy else '离线')
        self.detail.setText('检查点面板显示程序状态；断开串口不代表程序返回。')

    @Slot(bool)
    def _transfer_busy(self, busy):
        self.sd_panel.setEnabled(not busy)
        self.debug_panel.set_available(not busy)
        self.connect_button.setEnabled(not busy)
        if busy:
            self.status.setText('传输中…')
            self.detail.setText('YL02 串口独占中。可在「串口传输」面板取消。')

    @Slot(bool, str)
    def _transfer_done(self, success, summary):
        self.status.setText('离线')
        self.detail.setText(summary + ('。' if success else '。详情见「串口传输」。'))

    @Slot()
    def _verify_loader(self) -> None:
        from .compat import verify_loader

        path, _ = QFileDialog.getOpenFileName(
            self, "选择加载器镜像", "", "加载器 (*.BIN *.bin);;所有文件 (*)"
        )
        if not path:
            return
        try:
            version = verify_loader(Path(path))
        except (ValueError, OSError) as exc:
            QMessageBox.warning(self, "加载器校验失败", str(exc))
        else:
            QMessageBox.information(
                self, "加载器校验通过",
                f"本地文件与 {version} 的 SHA-256 一致。\n此结果仅适用于所选文件，不代表设备版本。",
            )

    @Slot()
    def _toggle(self) -> None:
        if self.publish.is_busy() or self.debug_panel.is_busy() or self.sd_panel.worker.isRunning():
            return
        if self._worker is not None:
            self._worker.stop.set()
            self.connect_button.setChecked(True)
            self.connect_button.setEnabled(False)
            if not self._terminal:
                self.status.setText("正在停止…")
            return
        self._terminal = False
        self.publish.setEnabled(False)
        self.debug_panel.set_available(False)
        self.status.setText("发现设备中…")
        self.detail.setText("等待 RC1 LOGGER 枚举为串口。")
        self.connect_button.setText("停止观察")
        self._worker = _Observer(self)
        self.sd_panel.setEnabled(False)
        self.workspace.setCurrentWidget(self.logs)
        self._worker.received.connect(self._receive)
        self._worker.finished.connect(self._finished)
        self._worker.start()

    @Slot(object)
    def _receive(self, event: dict) -> None:
        self.logs.append_event(event)
        kind = event.get("event")
        if self._terminal:
            return
        if kind != 'log':
            self.status.setProperty('state', kind)
            self.status.style().unpolish(self.status)
            self.status.style().polish(self.status)
        if kind == "ready":
            self.detail.setText(f"等待 RC1 LOGGER 枚举为串口 · 最长 {event.get('wait_s', '—')} 秒")
        elif kind == "connected":
            self.status.setText("核对身份中…")
            self.detail.setText(f"串口 {event.get('port', '—')} 已打开，等待 HELLO。")
        elif kind == "hello":
            self.status.setText("接收日志中")
            self.detail.setText("已收到 HELLO，固件版本需另行核对。")
        elif kind == "complete":
            self.status.setText("接收完成")
            self.detail.setText("等待设备断开。手动停止将结束本轮观察。")
        elif kind == "disconnected":
            self._terminal = True
            self.status.setText("设备已断开")
            data = "数据完整" if event.get("data_complete") else "数据未收齐"
            self.detail.setText(f"连接时长 {event.get('elapsed_ms', '—')} ms · {data} · 应用返回尚未核实。")
        elif kind == "error":
            self._terminal = True
            self.status.setText("观察异常")
            self.detail.setText(str(event.get("message", "请查看设备日志。")))

    @Slot()
    def _finished(self) -> None:
        worker = self._worker
        worker.wait()
        self._worker = None
        worker.deleteLater()
        self.logs.stop_archive()
        self.sd_panel.setEnabled(True)
        self.publish.setEnabled(True)
        self.debug_panel.set_available(True)
        if self._closing:
            self.close()
            return
        if not self._terminal:
            self.status.setText("离线")
            self.detail.setText("观察已停止。重新开始将再次发现设备。")
        self.connect_button.setText("开始观察")
        self.connect_button.setChecked(False)
        self.connect_button.setEnabled(True)

    def closeEvent(self, event: QCloseEvent) -> None:
        if self.sd_panel.worker.isRunning():
            self.sd_panel.worker.requestInterruption()
            event.ignore()
            self.setEnabled(False)
            QTimer.singleShot(100,self.close)
            return
        self.files.cancel()
        self.publish.cancel()
        self.debug_panel.request_stop()
        if self._worker is None and not self.files.is_busy() and not self.publish.is_busy() and not self.debug_panel.is_busy():
            self._save_layout()
            super().closeEvent(event)
            return
        event.ignore()
        self._closing = True
        self.setEnabled(False)
        if self._worker is not None:
            self._toggle()
        else:
            QTimer.singleShot(50, self.close)

    def _save_layout(self):
        self._settings.setValue('geometry', self.saveGeometry())
        self._settings.setValue('layout', self.saveState(2))

    @Slot()
    def _shutdown(self) -> None:
        # app.quit() can bypass closeEvent and stop dispatching queued signals.
        from PySide6.QtCore import QCoreApplication, QEvent
        if self.isVisible():
            self._save_layout()
        self.publish.shutdown()
        self.sd_panel.worker.requestInterruption()
        self.sd_panel.worker.wait()
        self.debug_panel.shutdown()
        self.files.shutdown()
        if self._worker is not None:
            self._worker.stop.set()
            self._worker.wait()
            QCoreApplication.sendPostedEvents(self, QEvent.Type.MetaCall)
        self.logs.stop_archive()


def main() -> int:
    app = QApplication(sys.argv)
    app.setApplicationName("YILink")
    app.setStyle("Fusion")
    palette = app.palette()
    for role, color in {
        QPalette.Window: "#282d35", QPalette.WindowText: "#dedfe2",
        QPalette.Base: "#1b1c1f", QPalette.Text: "#dedfe2",
        QPalette.Button: "#35373c", QPalette.ButtonText: "#dedfe2",
        QPalette.Highlight: "#264f78", QPalette.HighlightedText: "#ffffff",
        QPalette.PlaceholderText: "#b0b4bd", QPalette.Link: "#70b8ff",
    }.items():
        palette.setColor(role, QColor(color))
    app.setPalette(palette)
    window = MainWindow()
    window.show()
    return app.exec()


if __name__ == "__main__":
    sys.exit(main())

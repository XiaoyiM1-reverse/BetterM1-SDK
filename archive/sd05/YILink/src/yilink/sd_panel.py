from datetime import datetime
from pathlib import Path
from importlib.resources import files
import hashlib
import json
import time
from PySide6.QtCore import QThread, Signal, QStandardPaths
from PySide6.QtWidgets import QWidget, QVBoxLayout, QLabel, QPushButton, QPlainTextEdit
from serial.tools.list_ports import comports
from .transport import USB_ID
from .acceptance import run
from .verify_session import verify


def samples():
    data=tuple(files('yilink').joinpath(name+'.bin').read_bytes() for name in ('hello05','timer05'))
    if [hashlib.sha256(b).hexdigest() for b in data]!=['8b2d9f3b972e87f8a6d6822254e46431a9757537ac601ed6d7c25fec25df6edb','fee1cbb17d538e910b35b8ab284f5b79b9361d6c48cc84ebd4a86c158270ae33']:
        raise ValueError('SD05 样本摘要不匹配')
    return data


class Worker(QThread):
    message=Signal(str)
    def run(self):
        try:
            data=samples()
            deadline=time.monotonic()+90
            while not self.isInterruptionRequested():
                ports=[p.device for p in comports() if (p.vid,p.pid)==USB_ID]
                if len(ports)>1: raise ValueError('只保留一台调试设备')
                if ports: break
                if time.monotonic()>=deadline: raise TimeoutError('90 秒内未找到设备')
                self.msleep(200)
            if self.isInterruptionRequested(): return
            folder=Path(QStandardPaths.writableLocation(QStandardPaths.AppLocalDataLocation))/'logs'
            folder.mkdir(parents=True,exist_ok=True)
            path=folder/datetime.now().strftime('sd05-%Y%m%d-%H%M%S-%f.jsonl')
            self.message.emit(f'发现 {ports[0]} · 日志 {path}')
            with path.open('x',encoding='utf8') as log:
                run(ports[0],log,300,resident=True,samples=data,notify=self.message.emit,cancelled=self.isInterruptionRequested)
            with path.open(encoding='utf8') as stream:
                result=verify(map(json.loads,stream),300)
            self.message.emit(f"SD05 快照与内置自测 {result['status']} · 未执行外部 ELF，未验证在线读写卡")
        except Exception as exc:
            self.message.emit(f'已停止 · {exc}')


class SDPanel(QWidget):
    busy=Signal(bool)
    def __init__(self):
        super().__init__()
        box=QVBoxLayout(self)
        self.button=QPushButton('开始 SD05 快照与内置自测')
        self.state=QLabel('仅适用 SD05 · 读取启动快照，覆盖 RAM 测试槽，不写卡')
        self.state.setWordWrap(True)
        self.output=QPlainTextEdit(readOnly=True)
        for widget in (self.button,self.state,self.output):box.addWidget(widget)
        self.worker=Worker(self)
        self.worker.message.connect(self.display)
        self.worker.finished.connect(self.done)
        self.button.clicked.connect(self.toggle)

    def display(self,text):
        self.state.setText(text)
        self.output.appendPlainText(datetime.now().strftime('%H:%M:%S  ')+text)

    def toggle(self):
        if self.worker.isRunning():
            self.worker.requestInterruption()
            self.button.setEnabled(False)
            self.display('正在停止，等待串口释放…')
            return
        self.busy.emit(True)
        self.button.setText('停止验收')
        self.display('等待 FFFE:0CDC 枚举 · 最长 90 秒')
        self.worker.start()

    def done(self):
        self.button.setText('开始 SD05 快照与内置自测')
        self.button.setEnabled(True)
        self.busy.emit(False)

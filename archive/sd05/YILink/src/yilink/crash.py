"""Offline BMCR v1 records. No probe, target commands or external symbol server."""
from dataclasses import dataclass
from io import BytesIO
from pathlib import Path
from struct import Struct
from zlib import crc32

from elftools.elf.elffile import ELFFile
from PySide6.QtWidgets import (QFileDialog, QHBoxLayout, QLabel, QLineEdit,
                               QPlainTextEdit, QPushButton, QVBoxLayout, QWidget)

from .images import MAX_FILE, parse_elf

WIRE = Struct('<4sHH32s10I')
KINDS = {1: 'Undefined instruction', 2: 'Prefetch Abort', 3: 'Data Abort'}


@dataclass(frozen=True)
class CrashRecord:
    build_id: str
    session_id: int
    kind: int
    pc: int
    lr: int
    sp: int
    cpsr: int
    fsr: int
    far: int

    def summary(self):
        return (f'{KINDS[self.kind]} · Session ID {self.session_id}\nBuild ID {self.build_id}\n'
                f'PC 0x{self.pc:08X}  LR 0x{self.lr:08X}  SP 0x{self.sp:08X}\n'
                f'CPSR 0x{self.cpsr:08X}  FSR 0x{self.fsr:08X}  FAR 0x{self.far:08X}')


def decode_crash(blob: bytes) -> CrashRecord:
    if len(blob) != WIRE.size:
        raise ValueError('记录必须恰为 80 字节')
    magic, version, size, build, session, kind, *regs, reserved, checksum = WIRE.unpack(blob)
    if (magic, version, size, reserved) != (b'BMCR', 1, WIRE.size, 0):
        raise ValueError('异常记录未提交或版本、长度、保留位错误')
    if crc32(blob[4:-4]) != checksum:
        raise ValueError('异常记录 CRC32 错误')
    if kind not in KINDS:
        raise ValueError('异常类型未知')
    return CrashRecord(build.hex(), session, kind, *regs)


def _source(blob, pc):
    elf = ELFFile(BytesIO(blob))
    if not elf.has_dwarf_info(strict=True):
        raise ValueError('调试 ELF 缺少 DWARF')
    dwarf = elf.get_dwarf_info(follow_links=False, relocate_dwarf_sections=False)
    for cu in dwarf.iter_CUs():
        program = dwarf.line_program_for_CU(cu)
        if not program:
            continue
        previous = None
        for row in program.get_entries():
            state = row.state
            if state is None:
                continue
            # end_sequence closes the preceding interval, never spans a gap.
            if previous and previous.address <= pc < state.address and previous.line:
                base = int(program['version'] < 5)
                index = previous.file - base
                files = program['file_entry']
                if not 0 <= index < len(files):
                    raise ValueError('DWARF 文件索引越界')
                item = files[index]
                name = item.name.decode('utf-8', 'replace')
                directory = item.dir_index - base
                dirs = program['include_directory']
                if 0 <= directory < len(dirs) and not Path(name).is_absolute():
                    name = dirs[directory].decode('utf-8', 'replace') + '/' + name
                return f'{name}:{previous.line}'
            previous = None if state.end_sequence else state
    raise ValueError('DWARF 无对应源码行')


def locate_crash(record: CrashRecord, session_id: int, deployed: bytes, debug: bytes) -> str:
    if record.session_id != session_id:
        raise ValueError('Session ID 不匹配')
    image = parse_elf(deployed)
    if image.digest != record.build_id:
        raise ValueError('Build ID 与部署 ELF SHA-256 不匹配')
    symbols = parse_elf(debug)

    def loads(info, blob):
        return [(s.va, s.pa, s.flags, s.memory, blob[s.offset:s.offset+s.files])
                for s in info.segments]

    if image.entry != symbols.entry or loads(image, deployed) != loads(symbols, debug):
        raise ValueError('调试 ELF 入口或 PT_LOAD 不匹配')
    if not any(s.flags & 1 and s.va <= record.pc < s.va+s.files for s in image.segments):
        raise ValueError('PC 不在可执行装载段')
    return _source(debug, record.pc)


def _read(path, limit):
    with Path(path).open('rb') as stream:
        return stream.read(limit+1)


class CrashPanel(QWidget):
    def __init__(self, parent=None):
        super().__init__(parent)
        layout = QVBoxLayout(self)
        layout.addWidget(QLabel('离线异常记录 · BMCR v1'))
        self.results = QPlainTextEdit(readOnly=True)
        self.paths = []
        for title in ('现场记录', '部署 ELF', '调试 ELF'):
            row = QHBoxLayout()
            edit = QLineEdit()
            edit.textChanged.connect(self.results.clear)
            button = QPushButton(title)
            button.clicked.connect(lambda _, e=edit, t=title: self._browse(e, t))
            row.addWidget(button)
            row.addWidget(edit)
            layout.addLayout(row)
            self.paths.append(edit)
        self.session = QLineEdit(placeholderText='独立记录的 Session ID（十进制）')
        self.session.textChanged.connect(self.results.clear)
        layout.addWidget(self.session)
        button = QPushButton('读取现场并核对源码位置')
        button.clicked.connect(self.analyze)
        layout.addWidget(button)
        layout.addWidget(self.results)

    def _browse(self, edit, title):
        path, _ = QFileDialog.getOpenFileName(self, title)
        if path:
            edit.setText(path)

    def analyze(self):
        self.results.clear()
        path, deployed, debug = (e.text().strip() for e in self.paths)
        try:
            record = decode_crash(_read(path, WIRE.size))
            self.results.setPlainText(record.summary())
            session = self.session.text().strip()
            if not session.isdecimal() or len(session) > 10 or int(session) > 0xffffffff:
                raise ValueError('请填写独立的 uint32 Session ID')
            location = locate_crash(record, int(session), _read(deployed, MAX_FILE),
                                    _read(debug, MAX_FILE))
            self.results.appendPlainText(f'身份与装载段核对通过 · PC → {location}')
        except Exception as exc:  # isolate file/ELF/DWARF parser errors at the UI boundary
            self.results.appendPlainText(f'未定位：{exc}')

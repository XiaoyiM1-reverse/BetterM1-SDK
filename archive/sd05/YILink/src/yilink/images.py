"""Read-only YILoader P1-A RC1 ELF inspection. No device or execution path."""

from dataclasses import dataclass
from hashlib import sha256
from io import BytesIO
from pathlib import Path

from elftools.common.exceptions import ELFError
from elftools.elf.elffile import ELFFile
from PySide6.QtWidgets import (
    QFileDialog, QHBoxLayout, QLineEdit, QPlainTextEdit, QPushButton,
    QVBoxLayout, QWidget,
)

MAX_FILE = 32 << 20
HOST, RX, RW = 0x015DA020, 0x015E4000, 0x415EE000
ALIAS = 0x40000000
GUARD = RX - 32
RX_LIMIT, RW_LIMIT = 40960, 16352
RC1 = {
    'eb8949eac09c5360ae93702a3061d4115df3bd7c49bfddbbc809bf92fe1e56c3': 'YILoader.elf',
    '8b2d9f3b972e87f8a6d6822254e46431a9757537ac601ed6d7c25fec25df6edb': 'HELLO.ELF',
    'fee1cbb17d538e910b35b8ab284f5b79b9361d6c48cc84ebd4a86c158270ae33': 'TIMER.ELF',
    'd5afb35898c89fe26417ccd78792ced0b1312dfaf82ce68d59a6c4b791d9829f': 'LOGGER.ELF',
}


@dataclass(frozen=True)
class Segment:
    va: int
    pa: int
    offset: int
    files: int
    memory: int
    flags: int

    @property
    def end(self):
        return self.va + self.memory

    @property
    def permissions(self):
        return {4: 'R', 5: 'RX', 6: 'RW', 7: 'RWX'}[self.flags]


@dataclass(frozen=True)
class Symbol:
    name: str
    address: int
    size: int


@dataclass(frozen=True)
class Image:
    entry: int
    size: int
    digest: str
    segments: tuple[Segment, ...]
    symbols: tuple[Symbol, ...]

    def summary(self) -> str:
        first, data, *_ = self.segments
        lines = [
            f'RC1 段布局通过 · ARM ELF32 小端 · 入口 0x{self.entry:08X} · 文件 {self.size} B',
            f'发布摘要：{RC1.get(self.digest, "未匹配，非已核对的发布文件")}',
            f'SHA-256：{self.digest}', '',
        ]
        for s in self.segments:
            lines.append(f'PT_LOAD {s.permissions:3}  VA 0x{s.va:08X}  LMA 0x{s.pa:08X}  '
                         f'文件 {s.files} B  补零 {s.memory-s.files} B  内存 {s.memory} B')
        if self.entry == HOST:
            lines.append(f'宿主至守卫余量 {GUARD-(data.end-ALIAS)} B · 槽及外守卫预留 65600 B')
        else:
            lines.extend([f'RX 余量 {RX_LIMIT-first.memory} / {RX_LIMIT} B',
                          f'RW 余量 {RW_LIMIT-data.memory} / {RW_LIMIT} B（含补零区，占用独立核算）',
                          '栈预留 8192 B · 栈顶 0x415F4000（非实测）'])
        lines.append(f'符号 {len(self.symbols)} 个' if self.symbols else '无可用符号，可按虚拟地址查段')
        return '\n'.join(lines)

    def lookup(self, query: str) -> str:
        query = query.strip()
        if not query:
            return ''
        try:
            address = int(query, 0)
        except ValueError:
            found = [s for s in self.symbols if query.casefold() in s.name.casefold()]
            return '\n'.join(f'0x{s.address:08X}  {s.size} B  {s.name}' for s in found[:100]) or '未找到符号'
        lines = []
        for s in self.segments:
            if s.va <= address < s.end:
                delta = address - s.va
                where = f'文件偏移 0x{s.offset+delta:X}' if delta < s.files else '补零区，无文件偏移'
                lines.append(f'{s.permissions} +0x{delta:X} · {where}')
        for sym in self.symbols:
            if sym.address <= address < sym.address + max(sym.size, 1):
                lines.append(f'{sym.name}+0x{address-sym.address:X}')
        return '\n'.join(lines[:100]) or '地址未命中段或符号'


def _require(condition, reason):
    if not condition:
        raise ValueError(reason)


def _symbols(elf, blob):
    # Parse fixed-size records directly: avoid following recursive section links
    # or reading strings beyond the declared string table on damaged inputs.
    count, start = elf['e_shnum'], elf['e_shoff']
    if count == start == 0:
        return ()
    _require(0 < count <= 1024 and elf['e_shentsize'] == 40 and
             52 <= start <= len(blob)-count*40, '节表越界')
    sections = [elf.structs.Elf_Shdr.parse(blob[p:p+40]) for p in range(start, start+count*40, 40)]
    result = []
    total = 0
    for table in sections:
        if table.sh_type != 'SHT_SYMTAB':
            continue
        total += table.sh_size
        _require(table.sh_link < count and table.sh_entsize == 16 and table.sh_size % 16 == 0
                 and total <= 16*16384 and table.sh_offset+table.sh_size <= len(blob), '符号表越界或过大')
        strings = sections[table.sh_link]
        end = strings.sh_offset + strings.sh_size
        _require(strings.sh_type == 'SHT_STRTAB' and end <= len(blob), '字符串表越界')
        for p in range(table.sh_offset, table.sh_offset+table.sh_size, 16):
            item = elf.structs.Elf_Sym.parse(blob[p:p+16])
            if not item.st_name or item.st_shndx == 'SHN_UNDEF' or item.st_info.type == 'STT_FILE':
                continue
            pos = strings.sh_offset + item.st_name
            stop = blob.find(b'\0', pos, min(pos+1025, end))
            _require(stop >= pos, '符号名称越界或过长')
            name = blob[pos:stop].decode('utf-8', 'replace')
            if name and not name.startswith('$'):
                result.append(Symbol(name, item.st_value, item.st_size))
    return tuple(sorted(result, key=lambda s: s.address))


def parse_elf(blob: bytes) -> Image:
    _require(52 <= len(blob) <= MAX_FILE and blob[:9] == b'\x7fELF\1\1\1\0\0', '需要 ARM ELF32 小端文件（≤32 MiB）')
    try:
        elf = ELFFile(BytesIO(blob))
        entry = elf['e_entry']
        host = entry == HOST
        count = 3 if host else 2
        _require(elf['e_type'] == 'ET_EXEC' and elf['e_machine'] == 'EM_ARM' and
                 elf['e_version'] == 'EV_CURRENT' and elf['e_flags'] in (0x5000000, 0x5000200)
                 and elf['e_ehsize'] == 52 and entry in (HOST, RX), 'ELF 类型、架构、ABI 或入口不匹配')
        ph = elf['e_phoff']
        cursor = ph + count*32
        _require(elf['e_phnum'] == count and elf['e_phentsize'] == 32 and ph >= 52
                 and ph % 4 == 0 and cursor <= len(blob), '程序头数量或范围错误')
        segments = []
        for i in range(count):
            # Read only the header; never construct interpreters or dynamic segments.
            start = ph + i*32
            p = elf.structs.Elf_Phdr.parse(blob[start:start+32])
            s = Segment(p['p_vaddr'], p['p_paddr'], p['p_offset'], p['p_filesz'], p['p_memsz'], p['p_flags'])
            a = p['p_align']
            _require(p['p_type'] == 'PT_LOAD' and cursor <= s.offset <= len(blob)-s.files
                     and s.files <= s.memory and s.memory > 0, '段类型、文件范围或长度错误')
            cursor = s.offset+s.files
            _require(a > 0 and not a & (a-1) and (s.va-s.offset) % a == 0 and s.va % 32 == 0, '段对齐错误')
            _require(s.pa == s.va-(ALIAS if host and i else 0), '段加载地址错误')
            segments.append(s)
        code, data, *_ = segments
        _require(code.va == entry and code.files >= 4 and code.files == code.memory and data.flags == 6,
                 '入口、代码段或数据权限错误')
        if host:
            slot = segments[2]
            _require(code.flags in (5, 7) and data.pa == code.end and data.files == data.memory
                     and data.end % 32 == 0 and data.end <= ALIAS+GUARD, '宿主布局超界')
            _require(slot.flags in (4, 6) and slot.pa == GUARD and slot.files == slot.memory == 65600
                     and not any(blob[slot.offset:slot.offset+slot.files]), '预留槽范围或填充错误')
        else:
            _require(code.flags == 5 and code.memory <= RX_LIMIT, 'RX 权限错误或超预算')
            _require(data.va == RW and data.memory <= RW_LIMIT, 'RW 地址错误或侵入栈守卫')
        return Image(entry, len(blob), sha256(blob).hexdigest(), tuple(segments), _symbols(elf, blob))
    except ELFError as exc:
        raise ValueError(f'ELF 解析错误：{exc}') from exc


def inspect_elf(path: str | Path) -> Image:
    with Path(path).open('rb') as stream:
        return parse_elf(stream.read(MAX_FILE+1))


class ImagePanel(QWidget):
    def __init__(self, parent=None):
        super().__init__(parent)
        self.image = None
        layout = QVBoxLayout(self)
        row = QHBoxLayout()
        button = QPushButton('打开本地 ELF…')
        button.clicked.connect(self._choose)
        self.path = QLineEdit()
        self.path.setReadOnly(True)
        row.addWidget(button)
        row.addWidget(self.path)
        layout.addLayout(row)
        self.report = QPlainTextEdit('离线检查 RC1 段布局与发布摘要。只读，不执行镜像。')
        self.report.setReadOnly(True)
        layout.addWidget(self.report, 2)
        self.query = QLineEdit()
        self.query.setPlaceholderText('输入符号片段或虚拟地址（如 0x015E4000），回车查询，最多显示 100 项')
        self.query.returnPressed.connect(self._search)
        layout.addWidget(self.query)
        self.results = QPlainTextEdit()
        self.results.setReadOnly(True)
        layout.addWidget(self.results, 1)

    def _choose(self):
        path, _ = QFileDialog.getOpenFileName(self, '离线检查', '', 'ELF (*.elf *.ELF);;所有文件 (*)')
        if path:
            self.load_file(path)

    def load_file(self, path):
        self.image = None
        self.path.setText(str(path))
        self.results.clear()
        self.query.clear()
        try:
            self.image = inspect_elf(path)
            self.report.setPlainText(self.image.summary())
        except (OSError, ValueError) as exc:
            self.report.setPlainText(f'离线检查失败：{exc}')

    def _search(self):
        self.results.setPlainText(self.image.lookup(self.query.text()) if self.image else '请先打开有效镜像')

"""Run YILoader's model-only ARM ELF on a synthetic, read-only SD/FAT32 volume."""

import argparse
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import zlib

from unicorn import (
    UC_ARCH_ARM, UC_HOOK_CODE, UC_MODE_ARM, UC_PROT_EXEC, UC_PROT_READ,
    UC_PROT_WRITE, Uc,
)
from unicorn.arm_const import (
    UC_ARM_REG_CPSR, UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_R1,
    UC_ARM_REG_R2, UC_ARM_REG_R4, UC_ARM_REG_R11, UC_ARM_REG_SP,
    UC_CPU_ARM_926,
)

HERE = Path(__file__).resolve().parent
LABS = HERE.parents[1]
LOADER_BASE, LOADER_SIZE = 0x100000, 0x10000
HOST, STOP = 0x110000, 0x110008
SD_READ, SD_WRITE = HOST, HOST + 4
STACK, IO, INPUT, OUTPUT = 0x11F000, 0x111000, 0x111020, 0x111040
SLOT, SLOT_SIZE, MODULE_SP = 0x15E2000, 0x5000, 0x15E6FE0
GUEST_SENTINEL = 0xCC
MBR_START, RCA = 8192, 0x12340000
READ_BUDGET = 512
RW = UC_PROT_READ | UC_PROT_WRITE
RX = UC_PROT_READ | UC_PROT_EXEC


def elf_loads(blob):
    if blob[:6] != b'\x7fELF\x01\x01' or struct.unpack_from('<HH', blob, 16) != (2, 40):
        raise ValueError('expected ARM ELF32 LE executable')
    entry, offset = struct.unpack_from('<II', blob, 24)
    entsize, count = struct.unpack_from('<HH', blob, 42)
    assert entsize == 32 and 0 < count <= 32 and offset + entsize * count <= len(blob)
    segments = []
    for i in range(count):
        kind, off, vaddr, paddr, filesz, memsz, flags, _ = struct.unpack_from(
            '<8I', blob, offset + i * entsize)
        if kind == 1 and memsz:
            assert vaddr == paddr and filesz <= memsz and off + filesz <= len(blob)
            segments.append((vaddr, flags, blob[off:off + filesz], memsz))
    assert segments and any(addr <= entry < addr + len(data) and flags & 1
                            for addr, flags, data, _ in segments)
    return entry, segments


class Card:
    """D2's CMD17 register contract and a read-only sector overlay."""

    def __init__(self, fixture, image, scenario):
        self.fixture = fixture
        self.image = image
        self.scenario = scenario
        self.first = MBR_START if scenario == 'mbr' else 0
        self.sectors = self.first + fixture.SECTORS
        self.status = self.arg = self.block = 0
        self.cursor = 0
        self.source = b''
        self.reads = []

    def sector(self, lba):
        if self.first and lba == 0:
            mbr = bytearray(512)
            mbr[450] = 0x0C
            struct.pack_into('<II', mbr, 454, self.first, self.fixture.SECTORS)
            mbr[510:] = b'\x55\xaa'
            return bytes(mbr)
        block = lba - self.first
        assert 0 <= block < self.fixture.SECTORS
        self.image.seek(block * 512)
        data = bytearray(self.image.read(512))
        assert len(data) == 512
        if self.first and block in (0, 6):
            struct.pack_into('<I', data, 28, self.first)
        if block == self.fixture.DATA:
            # Reuse SDK's deterministic FAT32 image geometry and chains;
            # only change the known short-name directory entry used by this fixture.
            assert data[32:43] == b'MAIN    ELF'
            data[32:43] = b'TEST    ELF'
            if self.scenario == 'missing':
                data[32] = 0xE5
        if self.scenario in ('bad_crc', 'invalid_elf') and block == self.fixture.DATA + 3:
            data[20] ^= 1
        return bytes(data)

    def read(self, reg):
        if reg == 0x24:  # present, buffer-read enabled until W1C
            return 0x1FF0000 | (0x800 if self.status & 0x20 else 0)
        if reg == 0x30:
            return self.status
        if reg == 0x10:
            return 0x900  # ready / transfer
        if reg == 0x20:
            assert self.source and self.cursor < len(self.source) and not self.status
            word, = struct.unpack_from('<I', self.source, self.cursor)
            self.cursor += 4
            if self.cursor == 512:
                self.status = 2
            return word
        raise AssertionError(f'unexpected SD register read: {reg:#x}')

    def write(self, reg, val):
        if reg == 0x04:
            self.block = val
        elif reg == 0x08:
            self.arg = val
        elif reg == 0x0C:
            assert val == 0x113A0010, f'only CMD17 is modeled: {val:#x}'
            assert not self.status and self.block == 0x10200 and self.arg < self.sectors
            self.reads.append(self.arg)
            assert len(self.reads) <= READ_BUDGET
            self.cursor = 0
            self.source = b''
            if self.scenario == 'timeout' and self.arg == self.fixture.DATA + 3:
                return  # no command-complete event for the first data sector
            self.source = self.sector(self.arg)
            self.status = 0x21
        elif reg == 0x30:
            assert val in (1, 2, 0x20) and self.status & val
            self.status &= ~val
        else:
            raise AssertionError(f'unexpected SD register write: {reg:#x}={val:#x}')


def run(cpu, start, invoke, module, card, test_size, crc, ticks, *, expected_status,
        expected_fat, expected_yl, expected_rc):
    module_entry, module_segments = module
    slot_seed = bytes([GUEST_SENTINEL]) * SLOT_SIZE
    cpu.mem_write(SLOT, slot_seed)
    cpu.mem_write(IO, struct.pack('<III', 0, SD_READ, SD_WRITE))
    cpu.mem_write(INPUT, struct.pack('<6I', IO, card.sectors, RCA, test_size, crc, ticks))
    cpu.mem_write(OUTPUT, b'\xdd' * 36)
    hits = []
    handoffs = []

    def sd_call(u, address, _size, _):
        assert u.reg_read(UC_ARM_REG_R0) == 0
        reg = u.reg_read(UC_ARM_REG_R1)
        if address == SD_READ:
            u.reg_write(UC_ARM_REG_R0, card.read(reg))
        else:
            assert address == SD_WRITE
            card.write(reg, u.reg_read(UC_ARM_REG_R2))
        u.reg_write(UC_ARM_REG_PC, u.reg_read(UC_ARM_REG_LR))

    def authorize_model_fetch(u, address, _size, _):
        assert address == invoke and u.reg_read(UC_ARM_REG_R0) == module_entry
        handoffs.append(address)
        next_gap = SLOT
        for addr, flags, data, size in sorted(module_segments):
            assert next_gap <= addr and addr + size <= SLOT + 0x4000 and flags in (5, 6)
            gap_size = addr - next_gap
            if gap_size:
                assert u.mem_read(next_gap, gap_size) == slot_seed[:gap_size]
            next_gap = addr + size
            if flags & 1:
                # Emulator-only R/X transition before the trampoline branches.
                assert addr & 0xFFF == 0
                u.mem_protect(addr, (size + 0xFFF) & ~0xFFF, RX)
            assert u.mem_read(addr, size) == data.ljust(size, b'\x00')
        tail = SLOT + 0x4000 - next_gap
        if tail:
            assert u.mem_read(next_gap, tail) == slot_seed[:tail]

    def module_start(u, address, _size, _):
        assert address == module_entry
        hits.append(u.reg_read(UC_ARM_REG_SP))

    hooks = [cpu.hook_add(UC_HOOK_CODE, sd_call, begin=SD_READ, end=SD_WRITE),
             cpu.hook_add(UC_HOOK_CODE, authorize_model_fetch, begin=invoke, end=invoke),
             cpu.hook_add(UC_HOOK_CODE, module_start, begin=module_entry, end=module_entry)]
    try:
        cpu.mem_protect(SLOT, SLOT_SIZE, RW)
        cpu.reg_write(UC_ARM_REG_CPSR, 0xD3)  # SVC ARM state, IRQ/FIQ masked
        for reg, value in ((UC_ARM_REG_R0, INPUT), (UC_ARM_REG_R1, OUTPUT),
                           (UC_ARM_REG_SP, STACK), (UC_ARM_REG_LR, STOP)):
            cpu.reg_write(reg, value)
        for reg in range(UC_ARM_REG_R4, UC_ARM_REG_R11 + 1):
            cpu.reg_write(reg, 0x12340000 + reg)
        cpu.emu_start(start, STOP, count=30_000_000)
    finally:
        for hook in hooks:
            cpu.hook_del(hook)

    assert cpu.reg_read(UC_ARM_REG_PC) == STOP and cpu.reg_read(UC_ARM_REG_SP) == STACK
    assert all(cpu.reg_read(reg) == 0x12340000 + reg
               for reg in range(UC_ARM_REG_R4, UC_ARM_REG_R11 + 1))
    status = cpu.reg_read(UC_ARM_REG_R0)
    fat, yl, reads, rc, log_size, log = struct.unpack('<IIIiI16s', cpu.mem_read(OUTPUT, 36))
    assert (status, fat, yl, rc) == (expected_status, expected_fat, expected_yl, expected_rc), (
        card.scenario, status, fat, yl, reads, rc)
    assert 0 < reads == len(card.reads) <= READ_BUDGET and not card.status
    if card.scenario == 'timeout':
        first_file_sector = card.fixture.DATA + 3
        assert card.reads[-1] == first_file_sector and card.reads.count(first_file_sector) == 1
    assert handoffs == ([invoke] if status == 0 else [])
    assert hits == ([MODULE_SP] if status == 0 else [])
    if status == 0:
        assert (log_size, log) == (5, b'hello'.ljust(16, b'\x00'))
        assert cpu.mem_read(SLOT + 0x4000, 32) == b'\xa5' * 32
        assert cpu.mem_read(SLOT + SLOT_SIZE - 32, 32) == b'\x5a' * 32
    else:
        assert not log_size and log == bytes(16)
        assert cpu.mem_read(SLOT, SLOT_SIZE) == slot_seed
    print(f'model only: {card.scenario}: status={status} fat={fat} yl={yl:#x} '
          f'CMD17={reads} entry_hits={len(hits)} rc={rc} log={log[:log_size]!r}')


def main():
    if not __debug__:
        raise SystemExit('model checks require Python assertions')
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--loader', type=Path, required=True, help='yl_hosted_model.elf')
    parser.add_argument('--sdk', type=Path, default=LABS.parent / 'BetterM1-SDK')
    parser.add_argument('--yiloader', type=Path, default=LABS.parent / 'YILoader')
    parser.add_argument('--cc', default='arm-none-eabi-gcc')
    parser.add_argument('--nm', default='arm-none-eabi-nm')
    args = parser.parse_args()
    sys.path.insert(0, str(args.sdk.resolve() / 'tests' / 'storage'))
    import make_fat32 as fixture

    loader = args.loader.read_bytes()
    start, loader_segments = elf_loads(loader)
    symbols = subprocess.check_output([args.nm, '--defined-only', args.loader], text=True)
    invoke, = [int(line.split()[0], 16) for line in symbols.splitlines()
               if line.endswith(' T yl_hosted_model_invoke')]
    cpu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    cpu.ctl_set_cpu_model(UC_CPU_ARM_926)
    cpu.mem_map(LOADER_BASE, LOADER_SIZE, RW)
    cpu.mem_map(HOST, 0x1000, RX)
    cpu.mem_map(HOST + 0x1000, 0xF000, RW)
    cpu.mem_map(SLOT, SLOT_SIZE, RW)
    for addr, flags, data, size in loader_segments:
        assert LOADER_BASE <= addr and addr + size <= LOADER_BASE + LOADER_SIZE
        assert addr % 0x1000 == 0 and flags in (5, 6)
        cpu.mem_write(addr, data.ljust(size, b'\x00'))
        prot = RX if flags == 5 else RW
        cpu.mem_protect(addr, (size + 0xFFF) & ~0xFFF, prot)

    output_root = LABS / 'out'
    output_root.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='hosted-elf-model-', dir=output_root) as temp:
        scratch = Path(temp)
        test_elf = scratch / 'TEST.ELF'
        source = HERE.parent / 'elf'
        env = {**os.environ, **dict.fromkeys(('TEMP', 'TMP', 'TMPDIR'), temp)}
        subprocess.run([args.cc, '-mcpu=arm926ej-s', '-marm', '-mfloat-abi=soft', '-Os',
                        '-Wall', '-Wextra', '-Werror', '-ffreestanding', '-nostdlib',
                        '-Wl,--build-id=none', '-I', str(args.yiloader / 'module'),
                        '-T', str(source / 'module.ld'), str(source / 'module_entry.c'),
                        '-o', str(test_elf)], check=True, env=env)
        test = test_elf.read_bytes()
        module = elf_loads(test)
        assert 512 < len(test) <= 65536
        crc = zlib.crc32(test)
        invalid = bytearray(test)
        invalid[20] ^= 1  # EV_CURRENT -> EV_NONE; valid CRC, invalid ELF.
        # Temporary SDK fixture only. TEST.ELF exists on the model's read view;
        # no M1PLUS, BOOT, SD flash command, or persistent fixture is produced.
        card_path = scratch / 'sectors.fixture'
        fixture.create_image(card_path, test)
        print(f'model only: TEST.ELF {len(test)} bytes crc32={crc:08x}, entry={module[0]:#x}')
        with card_path.open('rb') as img:
            for name, ticks, extra, status, fr, yl, rc in (
                ('normal', 7, 0, 0, 0, 0, 42),
                ('mbr', 7, 0, 0, 0, 0, 42),
                ('negative', 0, 0, 0, 0, 0, -12),
                ('missing', 7, 0, 3, 4, 0xFFFFFFFF, 0),
                ('wrong_size', 7, 1, 4, 0, 0xFFFFFFFF, 0),
                ('bad_crc', 7, 0, 5, 0, 3, 0),
                ('invalid_elf', 7, 0, 5, 0, 3, 0),
                ('timeout', 7, 0, 5, 1, 3, 0),
                ('reload', 7, 0, 0, 0, 0, 42),
            ):
                card = Card(fixture, img, name)
                expected_crc = zlib.crc32(invalid) if name == 'invalid_elf' else crc
                run(cpu, start, invoke, module, card, len(test) + extra, expected_crc, ticks,
                    expected_status=status, expected_fat=fr, expected_yl=yl, expected_rc=rc)


if __name__ == '__main__':
    main()

"""Offline P1-A: one hosted loader, three FAT32 guests, no physical I/O."""
import argparse
from contextlib import ExitStack
import hashlib
import json
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile
import zlib

HERE = Path(__file__).resolve().parent
LAB = HERE.parents[1]
BASELINE = LAB / 'out/monitor/c58676e4'
sys.path[:0] = [str(HERE.parent / d) for d in ('cdc_physical', 'usb_hosted', 'monitor', 'p1a_usb')]
import pair
import check_monitor
import check_lab2d_storage as storage
from run_model import elf_loads
from unicorn import UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_R4, UC_ARM_REG_R11, UC_ARM_REG_CPSR

BASE, RW = pair.BASE, pair.RW
TOP = RW + 65536
DROP, SYNC = 0x2ce8, 0x2d40
REGS = range(UC_ARM_REG_R4, UC_ARM_REG_R11 + 1)
FAULTS = {'empty': 4, 'oversize': 4, 'bad_volume': 1, 'bad_chain': 5,
          'bad_magic': 5, 'bad_entry': 5, 'bad_code': 5, 'bad_data': 5}


def digest(data):
    return hashlib.sha256(data).hexdigest()


def loader(binary, elf, tmp):
    b = pair.lab.b
    data = binary.read_bytes()
    raw = tmp / 'model.raw'
    subprocess.run(['arm-none-eabi-objcopy', '-O', 'binary', elf, raw], check=True)
    assert raw.read_bytes() == data[32:], 'loader ELF and packaged bytes differ'
    hdr = struct.unpack_from('<8I', data)
    assert hdr[:5] == (b.MAGIC, b.VERSION, len(data), b.CACHED_BASE, b.CACHED_ENTRY)
    assert hdr[6:] == (b.FOR_F2, 0) and not sum(struct.unpack(f'<{len(data)//4}I', data)) & 0xffffffff
    listing = subprocess.check_output(['arm-none-eabi-nm', '-n', elf], text=True)
    symbols = {k: int(v, 16) for v, k in re.findall(r'^(\w+) \w (\S+)$', listing, re.M)}
    assert symbols['guest'] == RW and symbols['_start'] == b.ENTRY
    assert symbols['__image_end'] == b.BASE + len(data) == BASE + 65568
    return data, symbols


def reference(path, tmp):
    body, symbols = loader(path / 'M1PLUS.BIN', path / 'loader.elf', tmp)
    test = (path / 'TEST.ELF').read_bytes()
    meta = json.loads((path / 'MANIFEST.json').read_text(encoding='utf8'))
    assert meta['tag'] == 0xc58676e4
    assert digest(body) == meta['sha256'] == 'dc628841fe38bd32be890888dd9745dec828ecc1d623460dff8798ce454b78fc'
    assert digest(test) == meta['test_sha256'] == 'e752ad1355ffb93d88aea47578b38164902b9ddafce848f95baa134e2ee1dfd9'
    expected = meta.pop('active_cases')
    results = check_monitor.verify(pair, tmp, body, symbols, test, meta)
    assert meta['active_cases'] == expected
    return dict(loader_sha256=digest(body), guest_sha256=digest(test), usb=expected, cases=results)


class Slot:
    """Observe actual ARM calls. Only alias visibility, not CP15 timing, is synthetic."""
    def __init__(self, m, released):
        self.m, self.released = m, released
        for address in (DROP, SYNC, BASE):
            if address != BASE:
                m.load(address, bytes(4))
            m.cpu.hook_add(UC_HOOK_CODE, self.observe, begin=address, end=address)

    def begin(self, image, case):
        self.image, self.case, self.trace = image, case, []
        self.m.cpu.ctl_remove_cache(BASE, BASE + 65536)

    def guards(self):
        for addr in (RW - 32, TOP - 0x2020, TOP):
            assert self.m.read_bytes(addr, 32) == b'\xa6' * 32, hex(addr)

    def observe(self, cpu, addr, size, unused):
        m = self.m
        assert self.released() and cpu.reg_read(UC_ARM_REG_CPSR) & 255 == 0x13
        self.trace.append(addr)
        assert self.trace == [DROP, DROP, SYNC, BASE][:len(self.trace)]
        if addr == DROP:
            start = BASE + (0xc0000000 if len(self.trace) == 1 else 0)
            assert m.r[:2] == [start, start + 65535]
        elif addr == SYNC:
            view = bytearray(m.read_bytes(RW, 65536))
            if self.case == 'alias_error':
                view[1] ^= 1
            cpu.mem_write(BASE, bytes(view))
        else:
            assert m.r[13] == TOP
            self.guards()
            entry, segments = elf_loads(self.image)
            assert entry == BASE and len(segments) == 2
            for (va, flags, data, total), expected in zip(segments, (5, 6)):
                assert flags == expected and total <= 65536
                assert m.read_bytes(va, total) == data.ljust(total, b'\0'), hex(va)
            if self.case == 'stack_error':
                m.w32(TOP - 0x2020, 0)
            return
        m.pc = m.r[14]


def run(body, symbols, images, files, case, sequence=()):
    """Run zero or more d_fat_run calls before the single terminal OEM task."""
    calls = []
    normal_card = pair.Card(pair.fixture, files['logger' if case == 'bad_chain' else 'hello'], case)
    card = normal_card
    slot = None

    sizes = {'wrong_size': len(images['hello']) - 1, 'empty': 0, 'oversize': 0xffffffff}
    image = images['hello']
    ph = struct.unpack_from('<I', image, 28)[0]
    offsets = {'bad_magic': 0, 'bad_entry': 24, 'bad_code': struct.unpack_from('<I', image, ph + 4)[0],
               'bad_data': struct.unpack_from('<I', image, ph + 36)[0]}

    def sector(lba):
        data = bytearray(card.sector(lba))
        if case in sizes and lba == pair.fixture.DATA:
            struct.pack_into('<I', data, 60, sizes[case])
        if case == 'bad_volume' and lba == 0:
            return bytes(512)
        if case == 'bad_chain' and lba == pair.fixture.RESERVED:
            struct.pack_into('<I', data, 5 * 4, 0x0fffffff)  # first file cluster ends early
        if case in offsets:
            # SDK fixture starts MAIN (overlaid as TEST) at cluster 5.
            pos = offsets[case]
            if lba == pair.fixture.DATA + 3 + pos // 512:
                data[pos % 512] ^= 1
        return bytes(data)

    def setup(m, released):
        nonlocal slot, card
        slot = Slot(m, released)
        # struct arena: 2048 uint32 stack words precede the 128-word report.
        report = symbols['state'] + 0x40000000 + 8192
        for index, name in enumerate(sequence):
            image = images[name]
            speed = 'mbr' if index // 3 % 2 else 'normal'
            card = pair.Card(pair.fixture, files[name], speed)
            for addr in (0xc1594c4c, 0xc1594cb8):
                m.w32(addr, card.sectors)
            m.cpu.mem_write(report, bytes(512))
            m.w32(report + 20, card.sectors)
            m.w32(report + 24, storage.RCA >> 16)
            slot.begin(image, speed)
            if name == 'logger':
                import logger_bus
                usb_report = logger_bus.setup(m, released, speed)
            for reg in REGS:
                m.cpu.reg_write(reg, reg + index)
            rc = m.call(symbols['d_fat_run'], report, max_insn=150_000_000)
            w = struct.unpack('<128I', m.read_bytes(report, 512))
            assert not rc and not w[3] and not w[10] and released(), (index, name, rc, w[:36])
            assert m.r[13] == storage.STACK - 32 and all(m.cpu.reg_read(r) == r + index for r in REGS)
            assert m.cpu.reg_read(UC_ARM_REG_CPSR) & 255 == 0x13
            assert w[16:20] == (zlib.crc32(image), len(image), 0, 3), w[:36]
            assert w[24:30] == (0, len(image), 0, 2, BASE, 2)
            assert w[8] == w[30] and 0 < w[30] <= 1024 and w[31] == 0
            expected = {'hello': 42, 'timer': 3, 'logger': 0}[name]
            assert w[33:36] == (1, expected, 1) and slot.trace == [DROP, DROP, SYNC, BASE], w[:36]
            slot.guards()
            row = dict(call=index + 1, guest=name, volume=speed, reads=w[30], returned=w[34])
            if name == 'logger':
                row['usb'] = usb_report()
                assert row['usb']['packet'] == (512 if speed == 'mbr' else 64)
                assert row['usb']['records'] == 1000 and row['usb']['restored']
            calls.append(row)
            if index % 3 == 2:
                print(f'round {index // 3 + 1}: {row}', flush=True)
        card = normal_card
        if sequence:
            m.cpu.mem_write(report, bytes(512))
            for addr in (0xc1594c4c, 0xc1594cb8):
                m.w32(addr, card.sectors)
        slot.begin(images['hello'], case)

    data = pair.run(body, symbols, case, read_sector=sector, capacity=card.sectors, fat=True, setup=setup)
    if case == 'release':
        assert not data and not slot.trace
        return 'suppressed', calls
    w = struct.unpack('<128I', data)
    assert w[:2] == (0x54414644, 1) and not w[3]
    if case in ('normal', 'mbr', 'stack_error'):
        assert w[33:36] == (1, 42, int(case != 'stack_error')) and slot.trace[-1] == BASE
    else:
        assert not w[33] and BASE not in slot.trace
    if case in offsets or case == 'bad_crc':
        assert w[26] == 10, (case, w[:36])  # YI_IMAGE_UNTRUSTED before SDK load
    return dict(result=w[2], reads=w[30], entered=w[33], returned=w[34], image_status=w[26]), calls


def main():
    if not __debug__:
        raise SystemExit('enable Python assertions')
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('loader', 'elf', 'hello', 'timer', 'logger', 'report'):
        parser.add_argument('--' + key, type=Path, required=True)
    parser.add_argument('--baseline', type=Path, default=BASELINE)
    args = parser.parse_args()
    images = {k: getattr(args, k).read_bytes() for k in ('hello', 'timer', 'logger')}
    assert len(set(images.values())) == 3
    with tempfile.TemporaryDirectory(dir=HERE) as work, ExitStack() as stack:
        tmp = Path(work)
        baseline = reference(args.baseline, tmp)
        body, symbols = loader(args.loader, args.elf, tmp)
        files = {}
        for name, image in images.items():
            pair.fixture.create_image(tmp / name, image)
            files[name] = stack.enter_context((tmp / name).open('rb'))
        results = {}
        faults = {}
        oem = storage.OEM
        storage.OEM = tuple(a for a in oem if a != check_monitor.check_active.DELAY)
        try:
            for case, old in baseline['cases'].items():
                result, rows = run(body, symbols, images, files, case, tuple(images) * 10 if case == 'normal' else ())
                if case == 'normal':
                    calls = rows
                    assert len(calls) == 30
                if case == 'release':
                    assert result == old
                else:
                    for k in ('result', 'entered'):
                        assert result[k] == old[k], (case, result, old)
                results[case] = result
            for case, code in FAULTS.items():
                result, _ = run(body, symbols, images, files, case)
                assert result['result'] == code and not result['entered'], (case, result)
                faults[case] = result
        finally:
            storage.OEM = oem
    report = dict(hardware_verified=False, loader_sha256=digest(body), baseline=baseline,
                  guests={k: digest(v) for k, v in images.items()}, cases=results, faults=faults, calls=calls)
    args.report.write_text(json.dumps(report, indent=2) + '\n', encoding='utf8')
    print('PASS: 30 ARM926 calls on one loader instance;', len(results), 'differential cases;',
          len(faults), 'additional rejected inputs')


if __name__ == '__main__':
    main()

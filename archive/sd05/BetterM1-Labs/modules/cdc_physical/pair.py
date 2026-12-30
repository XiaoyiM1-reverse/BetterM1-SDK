"""Build and run the actual D2 task through FAT, guest entry and return."""
import argparse
import hashlib
import json
from pathlib import Path
import secrets
import struct
import subprocess
import sys
import tempfile
import zlib

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
SDK = ROOT.parent / 'BetterM1-SDK'
YL = ROOT.parent / 'YILoader'
sys.path[:0] = list(map(str, (ROOT, ROOT/'tools', SDK/'tests/storage', HERE.parent/'hosted_elf')))
import build_lab as lab
import make_fat32 as fixture
from check_lab2d_storage import run
from run_model import Card
from unicorn import UC_HOOK_CODE
from bus import EchoPassed

BASE = 0x015e4000
RW = BASE + 0x40000000
PROBE = 0x454c4601


def regress(out, body, symbols, test, probe, gated=False):
    results = {}
    with tempfile.TemporaryDirectory(dir=out) as tmp:
        path = Path(tmp)/'card'
        fixture.create_image(path, test)
        with path.open('rb') as image:
            for case, want in dict(normal=0, mbr=0, bad_crc=5, missing=3, wrong_size=4,
                                   deny_lock=1, dma=1, timeout=1, release=None,
                                   alias_error=10, stack_error=11).items():
                if case == 'stack_error' and not probe:
                    continue
                card = Card(fixture, image, case)
                trace = []

                def sector(lba):
                    data = bytearray(card.sector(lba))
                    if case == 'wrong_size' and lba == fixture.DATA:
                        struct.pack_into('<I', data, 60, len(test)-1)
                    return bytes(data)

                def setup(m, released):
                    if not probe:
                        from bus import install
                        install(m, case, results)
                        if gated:
                            from bus import inject_plug
                            inject_plug(m, released)
                        def terminal_check():
                            assert results[case]['bytes_echoed'] == 1025 and released()
                            raise EchoPassed()
                        m.terminal_check = terminal_check
                    def hook(cpu, addr, size, _):
                        assert released()
                        trace.append(addr)
                        if addr == 0x2ce8:
                            start = BASE + (0xc0000000 if len(trace) == 1 else 0)
                            assert m.r[:2] == [start, start+65535]
                        elif addr == 0x2d40:
                            # Unicorn maps aliases separately. Model visibility, not CP15 timing.
                            data = bytearray(m.read_bytes(RW, 65536))
                            if case == 'alias_error':
                                data[1] ^= 1
                            cpu.mem_write(BASE, bytes(data))
                        else:
                            assert m.r[13] == RW+65536 and trace == [0x2ce8,0x2ce8,0x2d40,BASE]
                            if case == 'stack_error':
                                m.w32(RW+0xdfe0, 0)
                            return
                        m.pc = m.r[14]
                    for addr in (0x2ce8, 0x2d40, BASE):
                        if addr != BASE:
                            m.load(addr, bytes(4))
                        m.cpu.hook_add(UC_HOOK_CODE, hook, begin=addr, end=addr)

                try:
                    report = run(body, symbols, case, read_sector=sector, capacity=card.sectors,
                                 fat=True, setup=setup)
                except EchoPassed:
                    assert not probe and case in ('normal','mbr') and trace[-1] == BASE
                    print(case, results[case])
                    continue
                if want is None:
                    assert not report and not trace
                    results[case] = 'suppressed'
                    continue
                w = struct.unpack('<128I', report)
                assert w[2] == want, (case, w[:36], trace)
                if want in (0, 11):
                    assert w[29] == 2 and w[33:36] == (1, PROBE if probe else 0, int(not want))
                    assert trace[-1] == BASE
                else:
                    assert BASE not in trace
                results[case] = dict(result=w[2], reads=w[30], entered=w[33], returned=w[34])
                print(case, results[case])
    return results


def main():
    if not __debug__:
        raise SystemExit('enable assertions')
    p = argparse.ArgumentParser()
    p.add_argument('--cdc-elf', type=Path)
    p.add_argument('--gated', action='store_true')
    args = p.parse_args()
    probe = args.cdc_elf is None
    if args.gated and probe:
        p.error('gated model requires --cdc-elf')
    tag = secrets.randbits(32) or 1
    out = ROOT/'out'/'cdc-physical'/f'{tag:08x}'
    out.mkdir(parents=True)
    lab.out = out
    import os
    for key in ('TMP', 'TEMP', 'TMPDIR'):
        os.environ[key] = str(out)
    elf_path = out/'TEST.ELF'
    if probe:
        subprocess.run(['arm-none-eabi-gcc', *lab.flags, '-I'+str(YL/'module'),
                        '-T', HERE/'probe.ld', HERE/'probe.c', '-o', elf_path], check=True)
    else:
        elf_path.write_bytes(args.cdc_elf.read_bytes())
    test = elf_path.read_bytes()
    src = ROOT/'src'
    sd, fat, elf = SDK/'bsp/sd', SDK/'middleware/fatfs', SDK/'middleware/elf'
    ff = SDK/'third_party/fatfs/source'
    sources = [src/'boot02_entry.S', src/'lab2d_storage.c', HERE/'loader.c', YL/'hosted/invoke.S',
               src/'lab2d_string.c', sd/'src/blockdev.c', sd/'src/sd_poll.c',
               fat/'diskio.c', ff/'ff.c', elf/'elf_loader.c']
    flags = ['-I'+str(d) for d in (SDK/'bsp/include', sd/'include', fat/'include', ff, elf, YL/'module')]
    flags += ['-T', HERE/'loader.ld', '-DD_FATFS', '-DBETTERM1_FATFS_READONLY=1',
              f'-DLC_RUN_TAG={tag}u', f'-DD_ELF_SIZE={len(test)}u', f'-DD_ELF_CRC={zlib.crc32(test)}u',
              f'-DD_EXPECTED={PROBE if probe else 0}u', '-mno-unaligned-access', '-ffunction-sections',
              '-fdata-sections', '-Wl,--gc-sections', '-Wl,--undefined=__aeabi_uidiv', '-lgcc']
    if args.gated:
        flags += ['-DUSB_GATE_REPORT']
    raw, symbols = lab.build('loader', sources, flags, allow_system_instructions=True)
    size, b = len(raw)+32, lab.b
    assert symbols['guest'] == RW and symbols['_start'] == b.ENTRY
    assert symbols['__image_end'] == b.BASE+size == BASE+65568 <= b.SAFE_BODY_END+1
    words = [b.MAGIC, b.VERSION, size, b.CACHED_BASE, b.CACHED_ENTRY, 0, b.FOR_F2, 0]
    words[5] = (-sum(words)-sum(struct.unpack(f'<{len(raw)//4}I', raw))) & 0xffffffff
    body = struct.pack('<8I', *words)+raw
    assert sum(struct.unpack(f'<{size//4}I', body)) & 0xffffffff == 0
    import check_lab2d_storage as base
    orig = base.OEM
    if args.gated:
        base.OEM = tuple(a for a in orig if a != 0x1967ec)
    try:
        results = regress(out, body, symbols, test, probe, args.gated)
    finally:
        base.OEM = orig
    meta = dict(tag=tag, image_bytes=size, sha256=hashlib.sha256(body).hexdigest(),
                test_sha256=hashlib.sha256(test).hexdigest(), crc=zlib.crc32(test), size=len(test),
                 profile='entry-probe' if probe else 'cdc-gated' if args.gated else 'cdc-engineering', hardware_verified=False,
                model_entry='executed', tests=results)
    (out/'MANIFEST.json').write_text(json.dumps(meta, indent=2), encoding='utf8')
    (out/'M1PLUS.BIN').write_bytes(body)
    print(out, size, len(test))


if __name__ == '__main__':
    main()

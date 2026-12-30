"""Build a fresh staging-only pair and exercise the exact D2 task under Unicorn."""
import hashlib
import json
import os
from pathlib import Path
import secrets
import struct
import subprocess
import sys
import tempfile
import zlib

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
SDK = Path(os.environ.get('YILOADER_SDK', ROOT.parent / 'BetterM1-SDK')).resolve()
YL = ROOT.parent / 'YILoader'
sys.path[:0] = list(map(str, (ROOT, ROOT/'tools', SDK/'tests/storage', HERE.parent/'hosted_elf')))
import build_lab as lab
import make_fat32 as fixture
from check_lab2d_storage import run
from run_model import Card, elf_loads, SLOT


def digest(blob):
    return hashlib.sha256(blob).hexdigest()


def decode(report, m):
    w = struct.unpack('<128I', report)
    if (w[:2] != (0x54414644, 1) or w[4] != m['tag'] or w[32] != 0x31475453
            or sum(w) & 0xffffffff or w[16:18] != (m['crc'], m['size'])):
        raise ValueError('wrong staging report, checksum, run tag or ELF binding')
    passed = (not any(w[i] for i in (2, 3, 10, 18, 24, 26, 31)) and w[19] == 3
              and w[25] == m['size'] and w[27:30] == (2, SLOT, 2)
              and 0 < w[7] == w[8] == w[30] <= 512 and 0 < w[13] < 1200000)
    return dict(staging_passed=passed, result=w[2], restore_error=w[3], host_error=w[10],
                elf_rc=w[26], verified=w[29], entry=hex(w[28]), reads=w[8], max_ticks=w[13])


def regress(out, module, symbols, test, meta):
    results = {}
    with tempfile.TemporaryDirectory(dir=out) as tmp:
        path = Path(tmp)/'fixture'
        fixture.create_image(path, test)
        with path.open('rb') as img:
            for case, expected in dict(normal=0, mbr=0, bad_crc=5, missing=3, wrong_size=4,
                                       deny_lock=1, dma=1, timeout=1, release=None).items():
                card = Card(fixture, img, case)

                def sector(lba):
                    data = bytearray(card.sector(lba))
                    if case == 'wrong_size' and lba == fixture.DATA:
                        struct.pack_into('<I', data, 60, len(test)-1)
                    return bytes(data)

                report = run(module, symbols, case, read_sector=sector, capacity=card.sectors, fat=True)
                if expected is None:
                    assert not report
                    results[case] = 'suppressed'
                else:
                    d = decode(report, meta)
                    assert d['result'] == expected and d['staging_passed'] == (expected == 0), (case, d)
                    if case == 'bad_crc':
                        assert d['elf_rc'] == 4
                    results[case] = d
                print(case, results[case])
    return results


def build():
    tag = secrets.randbelow(0xffffffff)+1
    out = ROOT/'out/elf-card'/f'{tag:08x}'
    out.mkdir(parents=True)
    lab.out = out
    for key in ('TMP', 'TEMP', 'TMPDIR'):
        os.environ[key] = str(out)
    src, guest = ROOT/'src', HERE.parent/'elf'
    subprocess.run(['arm-none-eabi-gcc', *lab.flags, '-I'+str(YL/'module'), '-T', guest/'module.ld',
                    guest/'module_entry.c', '-o', out/'TEST.ELF'], check=True)
    test = (out/'TEST.ELF').read_bytes()
    entry, segments = elf_loads(test)
    assert entry == SLOT and 512 < len(test) <= 65536
    assert [(a, f) for a, f, _, _ in segments] == [(SLOT, 5), (SLOT+4096, 6)]
    crc = zlib.crc32(test)
    sd, fat, elf = SDK/'bsp/sd', SDK/'middleware/fatfs', SDK/'middleware/elf'
    ff = SDK/'third_party/fatfs/source'
    sources = [src/'boot02_entry.S', src/'lab2d_storage.c', HERE/'stage.c', src/'lab2d_string.c',
               sd/'src/blockdev.c', sd/'src/sd_poll.c', fat/'diskio.c', ff/'ff.c', elf/'elf_loader.c']
    flags = ['-I'+str(p) for p in (SDK/'bsp/include', sd/'include', fat/'include', ff, elf)]
    flags += ['-T', ROOT/'linker/lab2d_fat.ld', '-DD_FATFS', '-DBETTERM1_FATFS_READONLY=1',
              f'-DLC_RUN_TAG={tag}u', f'-DD_ELF_SIZE={len(test)}u', f'-DD_ELF_CRC={crc}u',
              '-mno-unaligned-access', '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
              '-Wl,--undefined=__aeabi_uidiv', '-lgcc']
    body, sym = lab.build('stage', sources, flags, allow_system_instructions=True)
    size, b = len(body)+32, lab.b
    assert sym['_start'] == b.ENTRY and sym['__image_end'] == b.BASE+size and size <= 77488
    assert not {'disk_write', 'f_write', 'yi_elf_load_and_run', 'module_main', 'yl_hosted_model_invoke'} & sym.keys()
    assert 0x415da000 <= sym['isolated'] <= 0x415da000+size-0x4000
    words = [b.MAGIC, b.VERSION, size, b.CACHED_BASE, b.CACHED_ENTRY, 0, b.FOR_F2, 0]
    words[5] = (-sum(words)-sum(struct.unpack(f'<{len(body)//4}I', body))) & 0xffffffff
    module = struct.pack('<8I', *words)+body
    assert not sum(struct.unpack(f'<{size//4}I', module)) & 0xffffffff
    meta = dict(mode='staging-only', tag=tag, crc=crc, size=len(test), isolated=hex(sym['isolated']),
                image_bytes=size, sha256=digest(module), test_sha256=digest(test))
    meta['model'] = regress(out, module, sym, test, meta)
    (out/'MANIFEST.json').write_text(json.dumps(meta, indent=2), encoding='utf8')
    (out/'M1PLUS.BIN').write_bytes(module)
    print(out, size, digest(module), len(test), digest(test))


if __name__ == '__main__':
    if not __debug__:
        raise SystemExit('assertions required')
    if len(sys.argv) == 1:
        build()
    elif len(sys.argv) == 3:
        out = Path(sys.argv[1])
        m = json.loads((out/'MANIFEST.json').read_text(encoding='utf8'))
        assert m['mode'] == 'staging-only' and digest((out/'M1PLUS.BIN').read_bytes()) == m['sha256']
        assert digest((out/'TEST.ELF').read_bytes()) == m['test_sha256']
        result = decode(Path(sys.argv[2]).read_bytes(), m)
        print(result)
        sys.exit(not result['staging_passed'])
    else:
        raise SystemExit('build.py [pair_directory copied_report]')

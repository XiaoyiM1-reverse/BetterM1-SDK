"""Build the fail-closed ELF execution candidate and its exact offline pair."""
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
sys.path[:0] = list(map(str, (ROOT, ROOT / 'tools', SDK / 'tests/storage')))
sys.path.insert(0, str(HERE.parent / 'elf_card'))
import build_lab as lab
import make_fat32 as fixture

BASE = 0x015e2000


def digest(blob):
    return hashlib.sha256(blob).hexdigest()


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
    return entry, segments


def decode(report, meta):
    words = struct.unpack('<128I', report)
    if (words[:2] != (0x54414644, 1) or words[4] != meta['tag'] or
            words[32] != 0x31475845 or sum(words) & 0xffffffff or
            words[16:18] != (meta['crc'], meta['size'])):
        raise ValueError('wrong execution-candidate report')
    return dict(result=words[2], restore_error=words[3], host_error=words[10],
                elf_rc=words[26], verified=words[29], entry=hex(words[28]),
                reads=words[30], slot_nonoverlap=words[35], imb_proven=words[36])


def regress(out, body, symbols, test, meta):
    from check_lab2d_storage import run
    from build import Card
    results = {}
    with tempfile.TemporaryDirectory(dir=out) as tmp:
        image_path = Path(tmp) / 'fixture'
        fixture.create_image(image_path, test)
        with image_path.open('rb') as image:
            expected = dict(normal=9, mbr=9, bad_crc=5, missing=3, wrong_size=4,
                            deny_lock=1, dma=1, timeout=1, release=None)
            for case, want in expected.items():
                card = Card(fixture, image, case)

                def sector(lba):
                    data = bytearray(card.sector(lba))
                    if case == 'wrong_size' and lba == fixture.DATA:
                        struct.pack_into('<I', data, 60, len(test) - 1)
                    return bytes(data)

                report = run(body, symbols, case, read_sector=sector,
                             capacity=card.sectors, fat=True)
                if want is None:
                    assert not report
                    results[case] = 'suppressed'
                else:
                    got = decode(report, meta)
                    assert got['result'] == want, (case, got)
                    if want == 9:
                        assert got['verified'] == 2 and got['entry'] == hex(BASE)
                        assert got['slot_nonoverlap'] == 0 and got['imb_proven'] == 0
                    results[case] = got
                print('D2', case, results[case])
    return results


def main():
    if not __debug__:
        raise SystemExit('assertions required')
    out_root = ROOT / 'out' / 'elf-exec-card'
    tag = secrets.randbelow(0xffffffff) + 1
    out = out_root / f'{tag:08x}'
    out.mkdir(parents=True)
    lab.out = out
    for key in ('TEMP', 'TMP', 'TMPDIR'):
        os.environ[key] = str(out)

    guest = HERE.parent / 'elf'
    subprocess.run(['arm-none-eabi-gcc', *lab.flags, '-I' + str(YL / 'module'),
                    '-T', str(guest / 'module.ld'), str(guest / 'module_entry.c'),
                    '-o', str(out / 'TEST.ELF')], check=True)
    test = (out / 'TEST.ELF').read_bytes()
    entry, segments = elf_loads(test)
    assert entry == BASE and [(a, f) for a, f, _, _ in segments] == [
        (BASE, 5), (BASE + 4096, 6)]
    crc = zlib.crc32(test)

    src = ROOT / 'src'
    sd, fat, elf = SDK / 'bsp/sd', SDK / 'middleware/fatfs', SDK / 'middleware/elf'
    ff = SDK / 'third_party/fatfs/source'
    sources = [src / 'boot02_entry.S', src / 'lab2d_storage.c', HERE / 'exec_stage.c',
               src / 'lab2d_string.c', sd / 'src/blockdev.c', sd / 'src/sd_poll.c',
               fat / 'diskio.c', ff / 'ff.c', elf / 'elf_loader.c']
    flags = ['-I' + str(p) for p in (SDK / 'bsp/include', sd / 'include', fat / 'include',
                                     ff, elf)]
    flags += ['-T', ROOT / 'linker/lab2d_fat.ld', '-DD_FATFS',
              '-DBETTERM1_FATFS_READONLY=1', f'-DLC_RUN_TAG={tag}u',
              f'-DD_ELF_SIZE={len(test)}u', f'-DD_ELF_CRC={crc}u',
              '-mno-unaligned-access', '-ffunction-sections', '-fdata-sections',
              '-Wl,--gc-sections', '-Wl,--undefined=__aeabi_uidiv',
              '-Wl,--undefined=arm926_imb', '-lgcc']
    body, symbols = lab.build('exec_stage', sources, flags, allow_system_instructions=True)
    size, b = len(body) + 32, lab.b
    assert symbols['_start'] == b.ENTRY and symbols['__image_end'] == b.BASE + size
    assert size <= 77488
    listing = (out / 'exec_stage.lst').read_text(encoding='utf8')
    assert 'mcr' in listing and 'cr7, cr10, {1}' in listing
    assert 'cr7, cr10, {4}' in listing and 'cr7, cr5, {1}' in listing
    words = [b.MAGIC, b.VERSION, size, b.CACHED_BASE, b.CACHED_ENTRY, 0, b.FOR_F2, 0]
    words[5] = (-sum(words) - sum(struct.unpack(f'<{len(body) // 4}I', body))) & 0xffffffff
    module = struct.pack('<8I', *words) + body
    assert not sum(struct.unpack(f'<{size // 4}I', module)) & 0xffffffff

    meta = dict(mode='execution-candidate-fail-closed', tag=tag, crc=crc, size=len(test),
                image_bytes=size, sha256=digest(module), test_sha256=digest(test),
                hardware_execution='blocked', physical_slot_proven=False,
                imb_e0_e7_proven=False,
                hardware_block_reason='physical slot ownership and ARM926 E0-E7 '
                                     'instruction-memory proof are absent',
                model_loaded_execution='pending')
    meta['d2_model'] = regress(out, module, symbols, test, meta)
    loader = Path(os.environ.get('YILOADER_HOSTED_LOADER',
                   YL / 'out/hosted-elf-agent/hosted/yl_hosted_model.elf'))
    if not loader.is_file():
        raise SystemExit(f'missing hosted ARM926 loader model: {loader}')
    try:
        subprocess.run([sys.executable, str(HERE / 'run_unicorn_exec.py'),
                        '--loader', str(loader), '--test', str(out / 'TEST.ELF')], check=True)
    except subprocess.CalledProcessError as exc:
        if exc.returncode != 1:
            raise
        meta['model_loaded_execution'] = 'unavailable-unicorn-dependency'
    else:
        meta['model_loaded_execution'] = 'passed'
    (out / 'MANIFEST.json').write_text(json.dumps(meta, indent=2), encoding='utf8')
    (out / 'M1PLUS.BIN').write_bytes(module)
    for name in ('exec_stage.elf', 'exec_stage.bin', 'exec_stage.lst'):
        (out / name).unlink(missing_ok=True)
    print(out, size, digest(module), len(test), digest(test))


if __name__ == '__main__':
    main()

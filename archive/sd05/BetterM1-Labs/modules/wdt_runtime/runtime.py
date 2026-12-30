"""Hosted f2 return / busy / cooperative probes. Offline only."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import secrets
import struct
import subprocess
import sys
import zipfile
import zlib

HERE = Path(__file__).resolve().parent
CDC = HERE.parent/'cdc_physical'
DURATIONS = (5000, 100, 1000, 3000, 10000, 30000)
PROFILES = {'return': (0, 0), **{f'{name}-{ms}': (mode, ms) for ms in DURATIONS
                                for mode, name in enumerate(('busy', 'yield'), 1)}}


def workload(seed, loops):
    # Compose the affine recurrence by squaring; bounded even for a long run.
    a, b, n = 1664525, 1013904223, loops*32
    while n:
        if n & 1:
            seed = (a*seed+b) & 0xffffffff
        a, b, n = a*a & 0xffffffff, (a+1)*b & 0xffffffff, n >> 1
    return seed


def decode(meta, report):
    if len(report) != 512:
        raise ValueError('report length')
    w = struct.unpack('<128I', report)
    mode, ms = PROFILES[meta['profile']]
    tag = meta['tag']
    def check(ok, what):
        if not ok:
            raise ValueError(what)
    check(not sum(w) & 0xffffffff, 'checksum')
    check(tag and w[:5] == (0x54414644, 1, 0, 0, tag), 'host status or tag')
    check(w[5] and 0 < w[6] <= 65535 and w[7] == w[8] == w[30] and
          0 < w[30] <= 1024 and w[9] and not w[10] and 0 < w[13] < 1200000, 'SD status')
    check(w[16:20] == (meta['crc'], meta['size'], 0, 3) and
          w[24:30] == (0, meta['size'], 0, 2, 0x015e4000, 2), 'FAT/ELF binding')
    check(w[31:36] == (0, 0x32475845, 1, 0x454c4601, 1), 'return or guard')
    check(w[64:68] == (0x314c4457, tag, mode, ms), 'guest binding')
    sp, status, ctrl, start, ticks, loops, yields, acc = w[68:76]
    check(sp == 0x415f4000 and status == 0x13, 'stack/CPSR')
    if mode:
        check(ctrl in (0xb71b0010, 0xb71b0050) and start < 12000000, 'clock')
        check(ms*12000 <= ticks < ms*12000+6000000 and 0 < loops <= ms*20000, 'elapsed')
        check(ticks <= loops*6000000, 'impossible per-sample delta')
        check(yields == (loops if mode == 2 else 0) and acc == workload(tag, loops), 'workload')
    else:
        check(not any(w[70:76]), 'unexpected work')
    return dict(profile=meta['profile'], tag=tag, ticks=ticks, estimated_ms=ticks/12000,
                loops=loops, yields=yields, sp=hex(sp), reads=w[30])


def negatives(meta, data):
    cases = [data[:-1], data[:-1]+bytes([data[-1]^1])]
    for i in (2, 4, 10, 16, 17, 25, 28, 34, 35, 65, 66, 67, 69, 74, 75):
        w = list(struct.unpack('<128I', data))
        w[i] ^= 1
        w[-1] = -sum(w[:-1]) & 0xffffffff
        cases.append(struct.pack('<128I', *w))
    w = list(struct.unpack('<128I', data))
    w[68] = 0x415f2000
    w[-1] = -sum(w[:-1]) & 0xffffffff
    cases.append(struct.pack('<128I', *w))
    if w[72] > 6000000:
        w[68] = 0x415f4000
        w[73:76] = [1, int(w[66] == 2), workload(meta['tag'], 1)]
        w[-1] = -sum(w[:-1]) & 0xffffffff
        cases.append(struct.pack('<128I', *w))
    for bad in cases:
        try:
            decode(meta, bad)
        except ValueError:
            continue
        raise AssertionError('accepted bad report')
    return len(cases)


def simulate(pair, out, body, symbols, test, meta):
    # Extend only the model's guest interval. Keep pair.regress SD, cache,
    # stack and rejection assertions; no CDC peripheral model is installed.
    from unicorn.arm_const import UC_ARM_REG_CPSR
    original = pair.run
    def run(*args, setup, **kw):
        case = args[2]
        count = 0
        def init(m, released):
            setup(m, released)
            read = m.io_read
            tick = 11994000
            def guest_read(address, size):
                nonlocal tick
                if address == 0x22810054:
                    tick = (tick+12000) % 12000000
                    return tick
                return read(address, size)
            def hook(cpu, addr, size, _):
                nonlocal count
                assert released() and cpu.reg_read(UC_ARM_REG_CPSR)&255 == 0x13
                if addr == pair.BASE:
                    m.io_read = guest_read
                else:
                    assert m.r[0] == 1
                    count += 1
                    m.r[0], m.pc = 0, m.r[14]
            m.load(0x1967ec, bytes(4))
            for addr in (pair.BASE, 0x1967ec):
                m.cpu.hook_add(pair.UC_HOOK_CODE, hook, begin=addr, end=addr)
        report = original(*args, setup=init, **kw)
        if case in ('normal', 'mbr'):
            w = struct.unpack('<128I', report)
            assert w[2] == 0, (case, w[:36], w[64:76])
            result = decode(meta, report)
            assert result['yields'] == count and result['estimated_ms'] == PROFILES[meta['profile']][1]
            if case == 'normal':
                meta['simulation'] = result
                meta['negative_reports'] = negatives(meta, report)
                (out/'MODEL-ONLY.bin').write_bytes(report)
        return report
    import check_lab2d_storage as model
    oem = model.OEM
    model.OEM = tuple(a for a in oem if a != 0x1967ec)  # handled in init instead
    pair.run = run
    try:
        return pair.regress(out, body, symbols, test, True)
    finally:
        model.OEM = oem
        pair.run = original


def build(pair, root, profile):
    lab, sdk, yl = pair.lab, pair.SDK, pair.YL
    tag = secrets.randbits(32) or 1
    mode, ms = PROFILES[profile]
    out = root/profile
    out.mkdir()
    lab.out = out
    for key in ('TMP', 'TEMP', 'TMPDIR'):
        os.environ[key] = str(out)
    common = ['-I'+str(yl/'module'), f'-DLC_RUN_TAG={tag}u']
    elf_path = out/'TEST.ELF'
    subprocess.run(['arm-none-eabi-gcc', *lab.flags, *common, f'-DMODE={mode}', f'-DMS={ms}',
                    '-T', CDC/'probe.ld', HERE/'runtime.c', '-o', elf_path], check=True)
    test = elf_path.read_bytes()
    src = pair.ROOT/'src'
    sd, fat, elf = sdk/'bsp/sd', sdk/'middleware/fatfs', sdk/'middleware/elf'
    ff = sdk/'third_party/fatfs/source'
    sources = [src/'boot02_entry.S', src/'lab2d_storage.c', CDC/'loader.c', yl/'hosted/invoke.S',
               src/'lab2d_string.c', sd/'src/blockdev.c', sd/'src/sd_poll.c', fat/'diskio.c',
               ff/'ff.c', elf/'elf_loader.c', HERE/'runtime.c']
    flags = ['-I'+str(d) for d in (sdk/'bsp/include', sd/'include', fat/'include', ff, elf)]
    flags += [*common, '-T', CDC/'loader.ld', '-DD_FATFS', '-DBETTERM1_FATFS_READONLY=1',
              '-DHOST_REPORT', '-Wl,--wrap=d_fat_run', f'-DD_ELF_SIZE={len(test)}u',
              f'-DD_ELF_CRC={zlib.crc32(test)}u', f'-DD_EXPECTED={pair.PROBE}u',
              '-mno-unaligned-access', '-ffunction-sections', '-fdata-sections',
              '-Wl,--gc-sections', '-Wl,--undefined=__aeabi_uidiv', '-lgcc']
    raw, symbols = lab.build('loader', sources, flags, allow_system_instructions=True)
    size, b = len(raw)+32, lab.b
    assert symbols['guest'] == pair.RW and symbols['_start'] == b.ENTRY
    assert symbols['__image_end'] == b.BASE+size == pair.BASE+65568 <= b.SAFE_BODY_END+1
    words = [b.MAGIC, b.VERSION, size, b.CACHED_BASE, b.CACHED_ENTRY, 0, b.FOR_F2, 0]
    words[5] = (-sum(words)-sum(struct.unpack(f'<{len(raw)//4}I', raw))) & 0xffffffff
    body = struct.pack('<8I', *words)+raw
    assert sum(struct.unpack(f'<{size//4}I', body)) & 0xffffffff == 0
    meta = dict(tag=tag, profile=profile, hardware_verified=False, image_bytes=size,
                sha256=hashlib.sha256(body).hexdigest(), test_sha256=hashlib.sha256(test).hexdigest(),
                crc=zlib.crc32(test), size=len(test))
    meta['tests'] = simulate(pair, out, body, symbols, test, meta)
    (out/'MANIFEST.json').write_text(json.dumps(meta, indent=2), encoding='utf8')
    (out/'M1PLUS.BIN').write_bytes(body)
    with zipfile.ZipFile(out/f'{profile}.zip', 'w', zipfile.ZIP_DEFLATED) as z:
        for name in ('M1PLUS.BIN', 'TEST.ELF'):
            z.write(out/name, name)
    print(out, meta['simulation'], flush=True)


def main():
    if sys.argv[1:2] == ['decode'] and len(sys.argv) == 4:
        print(json.dumps(decode(json.loads(Path(sys.argv[2]).read_text()), Path(sys.argv[3]).read_bytes())))
        return
    if not __debug__:
        raise SystemExit('enable assertions')
    p = argparse.ArgumentParser()
    group = p.add_mutually_exclusive_group()
    group.add_argument('--all', action='store_true')
    group.add_argument('--profile', choices=PROFILES)
    args = p.parse_args()
    sys.dont_write_bytecode = True
    sys.path.insert(0, str(CDC))
    import pair
    root = pair.ROOT/'out/wdt-runtime'/secrets.token_hex(4)
    root.mkdir(parents=True)
    for profile in (PROFILES if args.all else [args.profile] if args.profile else list(PROFILES)[:3]):
        build(pair, root, profile)


if __name__ == '__main__':
    main()

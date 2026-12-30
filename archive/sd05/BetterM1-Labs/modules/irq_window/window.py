"""CORE05 Lab3. Offline f2 pair build derived from wdt_runtime/runtime.py."""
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
PROFILES = {'baseline': (0, None), 'irq': (128, 'IRQ'), 'fiq': (64, 'FIQ'), 'all': (192, 'ALL')}
PERIOD = 12000000
LIMIT = 4096


def decode(meta, data):
    def check(ok, msg):
        if not ok:
            raise ValueError(msg)
    check(len(data) == 512, 'length')
    w = struct.unpack('<128I', data)
    mask = PROFILES[meta['profile']][0]
    tag = meta['tag']
    check(not sum(w) & 0xffffffff, 'checksum')
    check(tag and w[:5] == (0x54414644, 1, 0, 0, tag), 'host status or tag')
    check(w[5] and 0 < w[6] <= 65535 and w[7] == w[8] == w[30] and
          0 < w[30] <= 1024 and w[9] and not w[10] and 0 < w[13] < 1200000, 'SD status')
    check(w[16:20] == (meta['crc'], meta['size'], 0, 3) and
          w[24:30] == (0, meta['size'], 0, 2, 0x015e4000, 2), 'FAT/ELF binding')
    check(w[31:36] == (0, 0x32475845, 1, 0x454c4601, 1), 'return or guard')
    check(w[64:68] == (0x33574649, tag, mask, 1200), 'guest binding')
    check(w[68:73] == (0x415f4000, 0x13, 0, 0x13 | mask, 0x13), 'stack or CPSR')
    ctrl, start, end, ticks, loops, fault = w[73:79]
    check(ctrl in (0xb71b0010, 0xb71b0050) and max(start, end) < PERIOD, 'timer')
    check(not fault and 0 < loops <= LIMIT and 1200 <= ticks <= PERIOD//2 and
          ticks == (end-start) % PERIOD, 'window')
    return dict(profile=meta['profile'], tag=tag, ticks=ticks, estimated_us=ticks/12,
                loops=loops, cpsr=list(map(hex, (w[69], w[71], w[72]))), reads=w[30])


def negatives(meta, data):
    cases = [data[:-1], data[:-1]+bytes([data[-1]^1])]
    for i in (2, 4, 10, 16, 17, 25, 28, 34, 35, *range(64, 79)):
        w = list(struct.unpack('<128I', data))
        w[i] ^= 8192 if i == 77 else 1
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
    from unicorn.arm_const import UC_ARM_REG_CPSR
    original = pair.run
    mask = PROFILES[meta['profile']][0]

    def run(*args, setup, **kw):
        case = args[2]

        def exercise(fault):
            states = []
            def init(m, released):
                if not fault:
                    setup(m, released)
                else:
                    # pair.regress keeps a single-use alias trace per card case.
                    def sync(cpu, addr, size, _):
                        assert released()
                        if addr == 0x2d40:
                            cpu.mem_write(pair.BASE, bytes(m.read_bytes(pair.RW, 65536)))
                        m.pc = m.r[14]
                    for addr in (0x2ce8, 0x2d40):
                        m.load(addr, bytes(4))
                        m.cpu.hook_add(pair.UC_HOOK_CODE, sync, begin=addr, end=addr)
                read, write = m.io_read, m.log_w
                tick = PERIOD-600
                def timer(address, size):
                    nonlocal tick
                    assert size == 4 and address in (0x22810050, 0x22810054)
                    if address == 0x22810050:
                        return 0 if fault == 3 and states else read(address, size)
                    states.append(m.cpu.reg_read(UC_ARM_REG_CPSR) & 255)
                    if fault == 2:
                        return PERIOD
                    if len(states) > 1:
                        tick = (tick + {4: PERIOD-1, 5: 0}.get(fault, 120)) % PERIOD
                    return tick
                def no_write(*args):
                    raise AssertionError('guest MMIO write')
                def leave(cpu, addr, size, _):
                    assert cpu.reg_read(UC_ARM_REG_CPSR) & 255 == 0x13
                    m.io_read, m.log_w = read, write
                def enter(cpu, addr, size, _):
                    assert released() and cpu.reg_read(UC_ARM_REG_CPSR) & 255 == 0x13
                    m.io_read, m.log_w = timer, no_write
                    cpu.hook_add(pair.UC_HOOK_CODE, leave, begin=m.r[14], end=m.r[14])
                m.cpu.hook_add(pair.UC_HOOK_CODE, enter, begin=pair.BASE, end=pair.BASE)
            data = original(*args, setup=init, **kw)
            if case in ('normal', 'mbr'):
                w = struct.unpack('<128I', data)
                assert w[72] == 0x13 and w[78] == fault, (w[:36], w[64:79])
                assert states == [0x13 | mask] * (1+w[77])
                if fault:
                    assert w[2] == 12 and w[34:36] == (0xfffffffc, 1)
                    assert w[77] == {2: 0, 3: 1, 4: 1, 5: LIMIT}[fault]
                    return w[77]
                result = decode(meta, data)
                assert result['ticks'] == 1200 and result['loops'] == 10
                if case == 'normal':
                    meta['simulation'] = result
                    meta['negative_reports'] = negatives(meta, data)
                    (out/'MODEL-ONLY.bin').write_bytes(data)
            return data

        if case == 'normal':
            meta['fault_loops'] = {name: exercise(i) for i, name in enumerate(
                ('bad_start', 'control_changed', 'backwards', 'stopped'), 2)}
        return exercise(0)

    pair.run = run
    try:
        return pair.regress(out, body, symbols, test, True)
    finally:
        pair.run = original


def build(pair, root, profile, *, package=None, guest=None, extra=(), host_extra=(), verify=simulate):
    lab, sdk, yl = pair.lab, pair.SDK, pair.YL
    tag = secrets.randbits(32) or 1
    kind = PROFILES[profile][1] if guest is None else None
    out = root/profile
    out.mkdir()
    lab.out = out
    for key in ('TMP', 'TEMP', 'TMPDIR'):
        os.environ[key] = str(out)
    common = ['-I'+str(yl/'module'), f'-DLC_RUN_TAG={tag}u']
    elf_path = out/'TEST.ELF'
    options = ['-DMASKED', '-DWINDOW_MASK=M1_INTERRUPT_'+kind] if kind else []
    guest = guest or HERE/'window.c'
    subprocess.run(['arm-none-eabi-gcc', *lab.flags, *common, *options, '-I'+str(sdk/'core/include'),
                    '-T', CDC/'probe.ld', guest, *extra, '-o', elf_path], check=True)
    test = elf_path.read_bytes()
    src = pair.ROOT/'src'
    sd, fat, elf = sdk/'bsp/sd', sdk/'middleware/fatfs', sdk/'middleware/elf'
    ff = sdk/'third_party/fatfs/source'
    sources = [src/'boot02_entry.S', src/'lab2d_storage.c', CDC/'loader.c', yl/'hosted/invoke.S',
               src/'lab2d_string.c', sd/'src/blockdev.c', sd/'src/sd_poll.c', fat/'diskio.c',
               ff/'ff.c', elf/'elf_loader.c', guest]
    flags = ['-I'+str(d) for d in (sdk/'bsp/include', sd/'include', fat/'include', ff, elf)]
    flags += [*common, '-T', CDC/'loader.ld', '-DD_FATFS', '-DBETTERM1_FATFS_READONLY=1',
              '-DHOST_REPORT', '-Wl,--wrap=d_fat_run', f'-DD_ELF_SIZE={len(test)}u',
              f'-DD_ELF_CRC={zlib.crc32(test)}u', f'-DD_EXPECTED={pair.PROBE}u',
              '-mno-unaligned-access', '-ffunction-sections', '-fdata-sections',
              '-Wl,--gc-sections', '-Wl,--undefined=__aeabi_uidiv', '-lgcc']
    raw, symbols = lab.build('loader', sources, [*flags, *host_extra], allow_system_instructions=True)
    size, b = len(raw)+32, lab.b
    assert symbols['guest'] == pair.RW and symbols['_start'] == b.ENTRY
    assert symbols['__image_end'] == b.BASE+size == pair.BASE+65568 <= b.SAFE_BODY_END+1
    words = [b.MAGIC, b.VERSION, size, b.CACHED_BASE, b.CACHED_ENTRY, 0, b.FOR_F2, 0]
    words[5] = (-sum(words)-sum(struct.unpack(f'<{len(raw)//4}I', raw))) & 0xffffffff
    body = struct.pack('<8I', *words)+raw
    assert sum(struct.unpack(f'<{size//4}I', body)) & 0xffffffff == 0
    meta = dict(tag=tag, profile=profile, hardware_verified=False, initial_candidate=not kind,
                image_bytes=size, sha256=hashlib.sha256(body).hexdigest(),
                test_sha256=hashlib.sha256(test).hexdigest(), crc=zlib.crc32(test), size=len(test))
    meta['tests'] = verify(pair, out, body, symbols, test, meta)
    (out/'MANIFEST.json').write_text(json.dumps(meta, indent=2), encoding='utf8')
    if not kind or (profile in ('irq', 'fiq', 'all') and package == profile):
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
    group.add_argument('--all', action='store_true', help='also simulate the three masked guests')
    group.add_argument('--package-fiq', dest='package', action='store_const', const='fiq', help='after baseline: package FIQ 100 us candidate')
    group.add_argument('--package-irq', dest='package', action='store_const', const='irq', help='after FIQ: package IRQ 100 us candidate')
    group.add_argument('--package-both', dest='package', action='store_const', const='all', help='after both single masks: package IRQ+FIQ 100 us candidate')
    args = p.parse_args()
    sys.dont_write_bytecode = True
    sys.path.insert(0, str(CDC))
    import pair
    root = pair.ROOT/'out/irq-window'/secrets.token_hex(4)
    root.mkdir(parents=True)
    profiles = PROFILES if args.all else [args.package or 'baseline']
    for profile in profiles:
        build(pair, root, profile, package=args.package)


if __name__ == '__main__':
    main()

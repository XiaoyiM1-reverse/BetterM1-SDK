"""CORE05 E: build and validate a hosted 3.2-f2 IRQ+FIQ sweep pair."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import secrets
import struct
import subprocess
import sys
import zipfile
import zlib

HERE = Path(__file__).resolve().parent
CDC = HERE.parent/'cdc_physical'
TABLE = tuple(tuple(map(int, row)) for row in re.findall(
    r'^STAGE\((\d+), (\d+), (\d+)\)$', (HERE/'stages.def').read_text(), re.M))
PROFILES = {'short': TABLE[:4], 'model-long': TABLE}
PROFILES['extended'] = TABLE
PROFILES['single-10s'] = ((10000000, 120120000, 40000000),)
PROFILES['model-seconds'] = TABLE[:2] + tuple(tuple(map(int, row)) for row in re.findall(
    r'^SECOND\((\d+), (\d+), (\d+)\)$', (HERE/'stages.def').read_text(), re.M))
PERIOD, YIELD_MAX = 12000000, 1200000
ARM_STATE = 0x13d30013
FAULTS = ('ok', 'entry-state', 'control', 'mask-state', 'start', 'sample',
          'budget', 'poll-limit', 'stalled', 'restore', 'yield-start',
          'yield-rc', 'yield-end', 'yield-interval', 'yield-state')


def words(data):
    return struct.unpack('<128I', data)


def decode(meta, data):
    def check(ok, why):
        if not ok:
            raise ValueError(why)
    check(len(data) == 512, 'length')
    w = words(data)
    profile, tag = meta['profile'], meta['tag']
    table = PROFILES[profile]
    check(not sum(w) & 0xffffffff, 'checksum')
    check(tag and w[:2] == (0x54414644, 1) and w[3:5] == (0, tag), 'host/tag')
    check(w[5] and 0 < w[6] <= 65535 and w[7] == w[8] == w[30] and
          0 < w[30] <= 1024 and w[9] and not w[10] and 0 < w[13] < 1200000, 'SD')
    check(w[16:20] == (meta['crc'], meta['size'], 0, 3) and
          w[24:30] == (0, meta['size'], 0, 2, 0x015e4000, 2), 'FAT/ELF binding')
    check(w[31:34] == (0, 0x32475845, 1) and w[35] == 1, 'entry/guard')
    check(w[64:67] == (0x31535749, tag, 0x415f4000) and w[68] == len(table), 'guest binding')
    ctrl, done, failure = w[67], w[69], w[70]
    failed_stage, fault = failure >> 8, failure & 255
    check(not any(w[71+8*len(table):127]), 'tail')
    valid_ctrl = ctrl in (0xb71b0010, 0xb71b0050)
    if not failure:
        check(w[2] == 0 and w[34] == 0x454c4601 and done == len(table) and valid_ctrl, 'success status')
    else:
        check(w[2] == 12 and w[34] == 0xfffffffc and 0 < fault < len(FAULTS), 'fault status')
        if fault == 2:
            check(not valid_ctrl and failed_stage == done == 0, 'control fault')
        else:
            check(valid_ctrl and failed_stage == done+1 <= len(table), 'failure stage')
    rows = []
    for i, (us, cap, polls) in enumerate(table, 1):
        start_at = 71+8*(i-1)
        row = w[start_at:start_at+8]
        state, start, end, ticks, loops, ys, ye, rc = row
        if i <= done:
            if profile == 'single-10s':
                check(ticks <= loops*120000, 'single window step bound')
            check(state == ARM_STATE and max(start, end, ys, ye) < PERIOD and not rc, f'stage {i}: state/clock/rc')
            check(us*12 <= ticks <= cap and ticks % PERIOD == (end-start) % PERIOD and
                  0 < loops <= polls and ticks <= loops*(PERIOD//2),
                  f'stage {i}: masked budget')
            gap = (ye-ys) % PERIOD
            check(0 < gap <= YIELD_MAX, f'stage {i}: yield budget')
            rows.append(dict(target_us=us, masked_ticks=ticks, estimated_masked_us=ticks/12,
                             polls=loops, yield_ticks=gap, estimated_yield_us=gap/12))
        elif i == failed_stage:
            check(loops <= polls, 'fault poll count')
            if fault not in (1, 9):
                check(state & 0xff0000ff == 0x13000013, 'fault restore')
            if 3 <= fault <= 9:
                check(not (ys or ye or rc), 'yield despite masked fault')
            if fault >= 10:
                check(state == ARM_STATE and us*12 <= ticks <= cap and
                      max(start, end) < PERIOD and ticks % PERIOD == (end-start) % PERIOD and loops > 0,
                      'yield without valid masked stage')
        else:
            check(not any(row), 'activity after failure')
    return dict(profile=profile, tag=tag, reads=w[30], passed=not failure,
                fault=FAULTS[fault], failed_stage=failed_stage or None,
                fault_row=list(w[71+8*(failed_stage-1):71+8*failed_stage]) if failed_stage else None,
                stages=rows)


def negatives(meta, data):
    cases = [data[:-1], data[:-1]+bytes([data[-1]^1])]
    for i in (2, 4, 10, 16, 17, 25, 28, 34, 35, 64, 65, 66, 67, 68, 69, 70,
              71, 72, 73, 74, 75, 76, 77, 78):
        w = list(words(data))
        # Poll and yield observations have a range, not an exact expected value.
        w[i] = (PROFILES[meta['profile']][0][2]+1 if i == 75 else
                PERIOD if i in (76, 77) else w[i] ^ 1)
        w[-1] = -sum(w[:-1]) & 0xffffffff
        cases.append(struct.pack('<128I', *w))
    for bad in cases:
        try:
            decode(meta, bad)
        except ValueError:
            continue
        raise AssertionError('accepted mutated report')
    return len(cases)


def build(pair, root, profile):
    # Same guest linker and wrapped host construction as irq_window/wdt_runtime.
    lab, sdk, yl = pair.lab, pair.SDK, pair.YL
    out = root/profile
    out.mkdir()
    lab.out = out
    for key in ('TMP', 'TEMP', 'TMPDIR'):
        os.environ[key] = str(out)
    tag = secrets.randbits(32) or 1
    common = ['-I'+str(yl/'module'), f'-DLC_RUN_TAG={tag}u']
    if profile in ('model-long', 'extended'):
        common += ['-DMODEL_LONG']
    if profile == 'model-seconds':
        common += ['-DMODEL_SECONDS']
    if profile == 'single-10s':
        common += ['-DSINGLE_10S']
    elf_path = out/'TEST.ELF'
    subprocess.run(['arm-none-eabi-gcc', *lab.flags, *common, '-I'+str(sdk/'core/include'),
                    '-T', CDC/'probe.ld', HERE/'sweep.c', '-o', elf_path], check=True)
    test = elf_path.read_bytes()
    src = pair.ROOT/'src'
    sd, fat, elf = sdk/'bsp/sd', sdk/'middleware/fatfs', sdk/'middleware/elf'
    ff = sdk/'third_party/fatfs/source'
    sources = [src/'boot02_entry.S', src/'lab2d_storage.c', CDC/'loader.c', yl/'hosted/invoke.S',
               src/'lab2d_string.c', sd/'src/blockdev.c', sd/'src/sd_poll.c', fat/'diskio.c',
               ff/'ff.c', elf/'elf_loader.c', HERE/'sweep.c']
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
    header = [b.MAGIC, b.VERSION, size, b.CACHED_BASE, b.CACHED_ENTRY, 0, b.FOR_F2, 0]
    header[5] = (-sum(header)-sum(struct.unpack(f'<{len(raw)//4}I', raw))) & 0xffffffff
    body = struct.pack('<8I', *header)+raw
    assert not sum(struct.unpack(f'<{size//4}I', body)) & 0xffffffff
    meta = dict(tag=tag, profile=profile, hardware_verified=False, offline_only=profile.startswith('model-'),
                image_bytes=size, sha256=hashlib.sha256(body).hexdigest(),
                test_sha256=hashlib.sha256(test).hexdigest(), crc=zlib.crc32(test), size=len(test),
                budget=[dict(target_us=us, max_ticks=cap, max_polls=polls)
                        for us, cap, polls in PROFILES[profile]])
    from model import simulate
    meta['tests'] = simulate(pair, out, body, symbols, test, meta)
    (out/'MANIFEST.json').write_text(json.dumps(meta, indent=2)+'\n', encoding='utf8')
    if profile in ('short','extended','single-10s'):
        (out/'M1PLUS.BIN').write_bytes(body)
        with zipfile.ZipFile(out/f'irq-sweep-{profile}.zip', 'w', zipfile.ZIP_DEFLATED) as z:
            for name in ('M1PLUS.BIN', 'TEST.ELF'):
                z.write(out/name, name)
    print(out, meta['simulation'], flush=True)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    cmds = p.add_subparsers(dest='command', required=True)
    b = cmds.add_parser('build')
    group = b.add_mutually_exclusive_group()
    group.add_argument('--all', action='store_true', help='short package plus 2/5/10 ms model only')
    group.add_argument('--extended', action='store_true', help='after short acceptance: package through 10 ms')
    group.add_argument('--seconds-model', action='store_true', help='simulate multi-wrap timing through 10 s; no card package')
    group.add_argument('--single-10s', action='store_true', help='experimental: one continuous 10 s mask; reset possible')
    d = cmds.add_parser('decode')
    d.add_argument('manifest', type=Path)
    d.add_argument('report', type=Path)
    args = p.parse_args()
    if args.command == 'decode':
        try:
            result = decode(json.loads(args.manifest.read_text(encoding='utf8')), args.report.read_bytes())
        except (ValueError, KeyError) as exc:
            p.exit(2, f'invalid sweep report: {exc}\n')
        print(json.dumps(result, indent=2))
        return 0 if result['passed'] else 1
    if not __debug__:
        p.error('build requires Python assertions')
    sys.dont_write_bytecode = True
    sys.path.insert(0, str(CDC))
    import pair
    root = pair.ROOT/'out/irq-sweep'/secrets.token_hex(4)
    root.mkdir(parents=True)
    for profile in (('short','model-long') if args.all else ('single-10s',) if args.single_10s else ('model-seconds',) if args.seconds_model else ('extended',) if args.extended else ('short',)):
        build(pair, root, profile)
    return 0


if __name__ == '__main__':
    raise SystemExit(main())

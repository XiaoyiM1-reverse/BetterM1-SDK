"""One ARM926 guest, existing f2 FAT/ELF pair and 512-byte report."""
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
CDC = HERE.parent / 'cdc_physical'
I, F, A = 0x80, 0x40, 0xc0
SVC, PERIOD, TARGET, LIMIT = 0x13, 12000000, 1200, 4096
PROFILES = (
    ('baseline', 0, 0), ('IRQ', I, 0), ('FIQ', F, 0), ('ALL', A, 0),
    ('IRQ/ALL', I, A), ('FIQ/ALL', F, A), ('IRQ/IRQ', I, I), ('FIQ/FIQ', F, F),
    ('ALL/IRQ', A, I), ('ALL/FIQ', A, F), ('IRQ/FIQ', I, F), ('FIQ/IRQ', F, I),
)
FAULTS = ('ok', 'before', 'outer_save', 'start', 'sample', 'jump', 'stopped',
          'inner_budget', 'inner_save', 'inner_restore', 'outer_restore', 'final_ctrl')


def check(ok, message):
    if not ok:
        raise ValueError(message)


def row(w, n):
    return w[67 + n * 5:72 + n * 5]


def decode(meta, data):
    check(len(data) == 512, 'length')
    w = struct.unpack('<128I', data)
    tag = meta['tag']
    check(sum(w) & 0xffffffff == 0, 'checksum')
    check(tag and w[:2] == (0x54414644, 1) and w[3:5] == (0, tag), 'host binding')
    check(w[2] in (0, 12) and w[33] == 1, f'host failure: {w[2]} (entered={w[33]})')
    check(w[5] and 0 < w[6] <= 65535 and w[7] == w[8] == w[30] and
          0 < w[30] <= 1024 and w[9] and not w[10] and 0 < w[13] < 1200000, 'SD status')
    check(w[16:20] == (meta['crc'], meta['size'], 0, 3) and
          w[24:30] == (0, meta['size'], 0, 2, 0x015e4000, 2), 'FAT/ELF binding')
    check(w[31:34] == (0, 0x32475845, 1) and w[35] == 1, 'return or guard')
    check(w[64:66] == (0x314e4649, tag), 'guest binding')
    ctrl = w[66]
    if w[2] == 12 and w[34] == 0xfffffffd and ctrl not in (0xb71b0010, 0xb71b0050):
        raise ValueError(f'guest invalid initial timer control: 0x{ctrl:08x}')
    check(ctrl in (0xb71b0010, 0xb71b0050), 'timer control')
    results = []
    for n, (label, outer, inner) in enumerate(PROFILES):
        states, saves, start, end, loops = row(w, n)
        fault = saves >> 24
        if fault:
            name = FAULTS[fault] if fault < len(FAULTS) else f'unknown-{fault}'
            raise ValueError(f'{label}: {name}; CPSR=0x{states:08x} after=0x{saves & 255:02x} '
                             f'saved=0x{(saves >> 8) & 65535:04x} cleanup=0x{loops >> 16:x} '
                             f'counter={start}->{end}, polls={loops & 65535}')
        before, active, nested, resumed = SVC, SVC | outer, 0, 0
        if inner:
            nested, resumed = SVC | outer | inner, SVC | outer
        check(states == before | active << 8 | nested << 16 | resumed << 24 and
              saves == SVC | (outer if inner else 0) << 16, f'{label}: CPSR or saved mask')
        check(max(start, end) < PERIOD, f'{label}: counter range')
        ticks = (end - start) % PERIOD
        check(0 < loops <= LIMIT and TARGET <= ticks <= PERIOD // 2, f'{label}: ticks or polls')
        results.append(dict(case=label, cpsr=[before, active, nested, resumed, SVC],
                            saved=[0, outer if inner else 0], start=start, end=end,
                            ticks=ticks, estimated_us=ticks / 12, polls=loops))
    check(w[2] == 0 and w[34] == 0x454c4601, 'guest result')
    return dict(tag=tag, timer_control=f'0x{ctrl:08x}', reads=w[30], cases=results)


def negatives(meta, data):
    def reject(bad):
        try:
            decode(meta, bad)
        except ValueError:
            return
        raise AssertionError('accepted bad report')

    reject(data[:-1])
    reject(data[:-1] + bytes([data[-1] ^ 1]))
    mutations = {i: 1 for i in (2, 4, 10, 16, 17, 25, 28, 34, 35, 64, 65, 66)}
    for n in range(len(PROFILES)):
        mutations.update({67 + 5*n + offset: bit for offset, bit in enumerate(
            (1, 1 << 16, 1 << 31, 1 << 31, 1 << 16))})
    for i, bit in mutations.items():
        w = list(struct.unpack('<128I', data))
        w[i] ^= bit
        w[-1] = -sum(w[:-1]) & 0xffffffff
        reject(struct.pack('<128I', *w))
    return len(mutations) + 2


def simulate(pair, out, body, symbols, test, meta, observer, text_bytes):
    from unicorn import arm_const
    cpsr_register = arm_const.UC_ARM_REG_CPSR
    gpr = tuple(getattr(arm_const, f'UC_ARM_REG_R{n}') for n in range(13))
    original = pair.run
    faults = dict(bad_start=(4, 3, 0), invalid_sample=(4, 4, 4),
                  ctrl_changed=(4, 4, 4), backwards=(4, 5, 4), stopped=(4, 6, LIMIT),
                  outer_budget=(4, 7, 1), inner_budget=(4, 7, 4),
                  bad_outer_saved=(4, 2, 0), bad_inner_saved=(4, 8, 3),
                  bad_outer_mask=(4, 2, 0), bad_inner_mask=(4, 8, 3),
                  bad_inner_restore=(4, 9, 8), bad_outer_restore=(4, 10, 10),
                  before_ctrl=(4, 1, 0), final_ctrl=(4, 11, 10))
    s, t = SVC | I, SVC | A
    normal_nested = [s, t, s, SVC]
    fault_trace = dict.fromkeys(faults, normal_nested)
    fault_trace.update(bad_start=[s, SVC], outer_budget=[s, SVC], bad_outer_saved=[s, SVC],
                       bad_outer_mask=[t, SVC], bad_inner_mask=[s, s, s, SVC],
                       bad_inner_restore=[s, t, t, SVC],
                       bad_outer_restore=[s, t, s, SVC | F, SVC], before_ctrl=[])

    def run(*args, setup, **kw):
        card_case = args[2]

        def exercise(fault=None):
            samples, transitions, visits = [], [], []
            fault_case, want, polls = faults.get(fault, (-1, 0, 0))

            def init(m, released):
                if fault is None:
                    setup(m, released)
                else:
                    # pair.regress's normal alias trace may run only once.
                    def sync(cpu, addr, size, _):
                        assert released()
                        if addr == 0x2d40:
                            cpu.mem_write(pair.BASE, bytes(m.read_bytes(pair.RW, 65536)))
                        m.pc = m.r[14]
                    for addr in (0x2ce8, 0x2d40):
                        m.load(addr, bytes(4))
                        m.cpu.hook_add(pair.UC_HOOK_CODE, sync, begin=addr, end=addr)
                read, write = m.io_read, m.log_w
                pending, preceding_mrs = False, None

                def timer(address, size):
                    assert size == 4 and address in (0x22810050, 0x22810054)
                    n = visits[-1] if visits else -1
                    if address == 0x22810050:
                        if n == fault_case:
                            if fault == 'before_ctrl' or (fault == 'ctrl_changed' and len(samples[n]) == 5):
                                return 0
                            if fault == 'final_ctrl' and transitions[n] == normal_nested:
                                return 0
                        return read(address, size)
                    count = len(samples[n])
                    samples[n].append(m.cpu.reg_read(cpsr_register) & 255)
                    value = PERIOD - 600 + 120 * count
                    if n == fault_case:
                        if (fault == 'bad_start' and count == 0) or (fault == 'invalid_sample' and count == 4):
                            return PERIOD
                        if fault == 'backwards' and count == 4:
                            value = PERIOD - 241
                        if fault == 'stopped' and count >= 4:
                            value = PERIOD - 240
                        if fault == 'outer_budget' and count == 1:
                            value = PERIOD + 300
                        if fault == 'inner_budget' and count == 4:
                            value = PERIOD + 600
                    return value % PERIOD

                def no_write(*args):
                    raise AssertionError('guest MMIO write')

                def observe(cpu, addr, size, _):
                    nonlocal pending, preceding_mrs
                    n = visits[-1] if visits else -1
                    if pending:
                        active = cpu.reg_read(cpsr_register)
                        ordinal = len(transitions[n]) + 1
                        if n == fault_case:
                            if (fault, ordinal) in (('bad_outer_saved', 1), ('bad_inner_saved', 2)):
                                reg = gpr[preceding_mrs]
                                cpu.reg_write(reg, cpu.reg_read(reg) ^ F)
                            if (fault, ordinal) in (('bad_outer_mask', 1), ('bad_inner_mask', 2),
                                                   ('bad_inner_restore', 3), ('bad_outer_restore', 4)):
                                active ^= F
                                cpu.reg_write(cpsr_register, active)
                        transitions[n].append(active & 255)
                        pending = False
                    if addr == observer:
                        assert m.r[0] == len(visits)
                        visits.append(m.r[0])
                        samples.append([])
                        transitions.append([])
                    instruction = int.from_bytes(cpu.mem_read(addr, size), 'little')
                    if instruction & 0x0fff0fff == 0x010f0000:  # MRS Rd,cpsr
                        preceding_mrs = (instruction >> 12) & 15
                    if instruction & 0x0ffffff0 == 0x0121f000:  # MSR cpsr_c,Rm
                        pending = True

                def leave(cpu, addr, size, _):
                    assert cpu.reg_read(cpsr_register) & 255 == SVC
                    m.io_read, m.log_w = read, write

                def enter(cpu, addr, size, _):
                    assert released() and cpu.reg_read(cpsr_register) & 255 == SVC
                    m.io_read, m.log_w = timer, no_write
                    cpu.hook_add(pair.UC_HOOK_CODE, leave, begin=m.r[14], end=m.r[14])

                m.cpu.hook_add(pair.UC_HOOK_CODE, enter, begin=pair.BASE, end=pair.BASE)
                m.cpu.hook_add(pair.UC_HOOK_CODE, observe, begin=pair.BASE, end=pair.BASE+text_bytes-1)

            data = original(*args, setup=init, **kw)
            if card_case in ('normal', 'mbr'):
                w = struct.unpack('<128I', data)
                assert visits == list(range(fault_case + 1 if fault else len(PROFILES)))
                for n in visits if not fault else visits[:-1]:
                    _, outer, inner = PROFILES[n]
                    s = SVC | outer
                    t = s | inner
                    assert transitions[n] == ([s, t, s, SVC] if inner else [s, SVC] if outer else [])
                    assert samples[n] == ([s] * 4 + [t] * 5 + [s] * 2 if inner else [s] * 11)
                if fault:
                    states, saves, _, _, detail = row(w, fault_case)
                    assert w[2] == 12 and w[34:36] == (0xfffffffc, 1)
                    assert (saves >> 24, detail & 65535) == (want, polls), (fault, row(w, fault_case))
                    assert not any(w[72 + 5*fault_case:127])
                    assert transitions[fault_case] == fault_trace[fault], (fault, transitions[fault_case])
                    assert (detail >> 16) == (1 if want == 9 else 2 if want == 10 else 0)
                    if fault == 'bad_inner_saved':
                        assert saves >> 16 & 255 == A and states >> 24 == SVC | I
                    if fault == 'bad_outer_saved':
                        assert saves >> 8 & 255 == F
                    try:
                        decode(meta, data)
                    except ValueError as exc:
                        assert str(exc).startswith('IRQ/ALL: ' + FAULTS[want] + ';')
                    else:
                        raise AssertionError('accepted a failed sequence')
                    return dict(fault=FAULTS[want], polls=polls, successful_prefix=fault_case,
                                cpsr_after_msrs=transitions[fault_case])
                result = decode(meta, data)
                assert all(r['ticks'] == TARGET and r['polls'] == 10 for r in result['cases'])
                if card_case == 'normal':
                    meta['simulation'] = result
                    meta['negative_reports'] = negatives(meta, data)
                    (out/'MODEL-ONLY.bin').write_bytes(data)
            return data

        if card_case == 'normal':
            meta['injected_faults'] = {name: exercise(name) for name in faults}
        return exercise()

    pair.run = run
    try:
        return pair.regress(out, body, symbols, test, True)
    finally:
        pair.run = original


def build(pair, out, tag):
    # Pairing follows irq_window: same hosted loader, ELF script, guards, and
    # M1PLUS checksum. Only the guest and the final report extension differ.
    lab, sdk, yl = pair.lab, pair.SDK, pair.YL
    out.mkdir(parents=True)
    lab.out = out
    for key in ('TMP', 'TEMP', 'TMPDIR'):
        os.environ[key] = str(out)
    common = ['-I'+str(yl/'module'), f'-DLC_RUN_TAG={tag}u']
    source, test_path = HERE/'nested.c', out/'TEST.ELF'
    subprocess.run(['arm-none-eabi-gcc', *lab.flags, *common, '-I'+str(sdk/'core/include'),
                    '-T', CDC/'probe.ld', '-fstack-usage', source, '-o', test_path], check=True)
    test = test_path.read_bytes()
    nm = lab.b.run(['arm-none-eabi-nm', '-n', str(test_path)], capture=True, quiet=True).stdout
    observer = next(int(line.split()[0], 16) for line in nm.splitlines() if line.endswith(' t run_case'))
    size_info = lab.b.run(['arm-none-eabi-size', str(test_path)], capture=True, quiet=True).stdout
    text, data, bss = map(int, size_info.splitlines()[-1].split()[:3])
    assert pair.BASE <= observer < pair.BASE + text <= pair.BASE + 4096 and data == 63*4
    src = pair.ROOT/'src'
    sd, fat, elf = sdk/'bsp/sd', sdk/'middleware/fatfs', sdk/'middleware/elf'
    ff = sdk/'third_party/fatfs/source'
    sources = [src/'boot02_entry.S', src/'lab2d_storage.c', CDC/'loader.c', yl/'hosted/invoke.S',
               src/'lab2d_string.c', sd/'src/blockdev.c', sd/'src/sd_poll.c', fat/'diskio.c',
               ff/'ff.c', elf/'elf_loader.c', source]
    flags = ['-I'+str(d) for d in (sdk/'bsp/include', sd/'include', fat/'include', ff, elf)]
    flags += [*common, '-T', CDC/'loader.ld', '-DD_FATFS', '-DBETTERM1_FATFS_READONLY=1',
              '-DHOST_REPORT', '-Wl,--wrap=d_fat_run', f'-DD_ELF_SIZE={len(test)}u',
              f'-DD_ELF_CRC={zlib.crc32(test)}u', f'-DD_EXPECTED={pair.PROBE}u',
              '-mno-unaligned-access', '-ffunction-sections', '-fdata-sections',
              '-Wl,--gc-sections', '-Wl,--undefined=__aeabi_uidiv', '-lgcc']
    raw, symbols = lab.build('loader', sources, flags, allow_system_instructions=True)
    length, b = len(raw)+32, lab.b
    assert symbols['guest'] == pair.RW and symbols['_start'] == b.ENTRY
    assert symbols['__image_end'] == b.BASE+length == pair.BASE+65568 <= b.SAFE_BODY_END+1
    words = [b.MAGIC, b.VERSION, length, b.CACHED_BASE, b.CACHED_ENTRY, 0, b.FOR_F2, 0]
    words[5] = (-sum(words)-sum(struct.unpack(f'<{len(raw)//4}I', raw))) & 0xffffffff
    body = struct.pack('<8I', *words)+raw
    assert sum(struct.unpack(f'<{length//4}I', body)) & 0xffffffff == 0
    meta = dict(tag=tag, profile='irq-nested', hardware_verified=False, image_bytes=length,
                sha256=hashlib.sha256(body).hexdigest(), test_sha256=hashlib.sha256(test).hexdigest(),
                crc=zlib.crc32(test), size=len(test), guest_bytes=dict(text=text, data=data, bss=bss))
    meta['tests'] = simulate(pair, out, body, symbols, test, meta, observer, text)
    (out/'MANIFEST.json').write_text(json.dumps(meta, indent=2), encoding='utf8')
    (out/'M1PLUS.BIN').write_bytes(body)
    archive = out/'irq-nested-candidate.zip'
    with zipfile.ZipFile(archive, 'w', zipfile.ZIP_DEFLATED) as z:
        for name in ('M1PLUS.BIN', 'TEST.ELF'):
            z.write(out/name, name)
    with zipfile.ZipFile(archive) as z:
        assert z.namelist() == ['M1PLUS.BIN', 'TEST.ELF'] and z.testzip() is None
        assert z.read('M1PLUS.BIN') == body and z.read('TEST.ELF') == test
    print(out, f'{len(PROFILES)} cases, {len(meta["tests"])} loader scenarios, '
          f'{len(meta["injected_faults"])} injected faults, {meta["negative_reports"]} decoder negatives')


def main():
    p = argparse.ArgumentParser()
    p.add_argument('action', nargs='?', default='build', choices=('build', 'decode'))
    p.add_argument('paths', nargs='*', type=Path)
    args = p.parse_args()
    if args.action == 'decode' and len(args.paths) == 2:
        manifest, report = args.paths
        try:
            print(json.dumps(decode(json.loads(manifest.read_text(encoding='utf8')), report.read_bytes()), indent=2))
        except ValueError as exc:
            p.exit(1, f'{exc}\n')
        return
    if args.action != 'build' or args.paths:
        p.error('use build or decode MANIFEST.json LCDFAT.BIN')
    if not __debug__:
        p.error('enable assertions for model validation')
    sys.dont_write_bytecode = True
    sys.path.insert(0, str(CDC))
    import pair
    tag = secrets.randbits(32) or 1
    build(pair, pair.ROOT/'out'/'irq-nested'/f'{tag:08x}', tag)


if __name__ == '__main__':
    main()

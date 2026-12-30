"""Package F: paired f2 raw Timer5 edge capture, offline only."""
import json
from pathlib import Path
import secrets
import struct
import sys

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE.parent / d) for d in ('irq_window', 'cdc_physical')]
import window

P = window.PERIOD
LIMIT = 1 << 23
CTRL = (0xb71b0010, 0xb71b0050)
FLAGS = ('control', 'state', 'stationary', 'limit', 'unexpected_drop', 'over')


def require(ok, reason):
    if not ok:
        raise ValueError(reason)


def decode(meta, data):
    require(len(data) == 512, 'length')
    w = struct.unpack('<128I', data)
    tag = meta['tag']
    require(meta['profile'] == 'edge' and tag and not sum(w) & 0xffffffff, 'binding/checksum')
    ctrl, end, n, post, flags, hits, repeats, over, peak, held = w[69:79]
    require(flags < 64 and w[:5] == (0x54414644, 1, 12 if flags else 0, 0, tag), 'host result')
    require(w[5] and 0 < w[6] <= 65535 and w[7] == w[8] == w[30] and
            0 < w[30] <= 1024 and w[9] and not w[10] and 0 < w[13] < 1200000, 'SD')
    require(w[16:20] == (meta['crc'], meta['size'], 0, 3) and
            w[24:30] == (0, meta['size'], 0, 2, 0x015e4000, 2) and
            w[31:36] == (0, 0x32475845, 1, 0xfffffffc if flags else 0x454c4601, 1), 'ELF')
    require(w[64:67] == (0x35474445, tag, 0x415f4000), 'guest')
    require(0 <= post <= 16 and post < n <= LIMIT if n else not post, 'lengths')
    require(bool(n) == (ctrl in CTRL), 'initial control')
    size = n-post
    ring = w[79:111]
    start = max(0, size-32)
    before = tuple(ring[i%32] for i in range(start, size))
    after = w[111:111+post]
    raw = before + after
    require(not any(ring[size:] + w[111+post:127]), 'padding')
    require(list(before) == sorted(before) and (not post or after[0] < before[-1]), 'edge')
    expected = int(ctrl not in CTRL or end != ctrl) | (2 if w[67:69] != (19,19) else 0)
    if n and post < 16:
        if n == LIMIT and not flags & 4:
            expected |= 8
        else:
            require(not post and n > 1024 and repeats >= 1024 and len(set(before)) == 1, 'stall')
            expected |= 4
    if post and (before[-1] < P-4096 or after[0] > 4096 or list(after) != sorted(after)):
        expected |= 16
    if peak > P:
        expected |= 32
    require(flags == expected, 'flags')
    require(peak == max(raw, default=0) and over == next((x for x in raw if x>P), 0)
            if not start or before[0] <= P else peak == max(raw) and P < over <= before[0], 'range')
    pairs = list(zip(raw, raw[1:]))
    for recorded, seen in [(hits, raw.count(P)), (repeats, sum(a == b for a,b in pairs)),
                           (held, sum(a == b == P for a,b in pairs))]:
        require(seen <= recorded <= seen+start, 'statistics')
    require(held <= repeats and held <= max(0,hits-1) and (not hits or peak >= P) and
            (not before or before[0] >= P or hits == raw.count(P)), 'terminal counts')
    return dict(profile='edge', tag=tag, ok=not flags, faults=[s for i,s in enumerate(FLAGS) if flags & (1<<i)],
                ctrl=[hex(ctrl),hex(end)], cpsr=w[67:69], reads=n, before=before, after=after,
                terminal_hits=hits, terminal_repeats=held, repeats=repeats, first_over=over, peak=peak)


def verify(pair, out, body, symbols, test, meta):
    from unicorn.arm_const import UC_ARM_REG_CPSR
    original = pair.run
    ramp = list(range(P-50, P))
    tail = list(range(16))
    cases = {
        'exclusive': (ramp + tail, 0),
        'inclusive': (ramp + [P] + tail, 0),
        'held': (ramp + [P]*40 + tail, 0),
        'over': (ramp + [P+1, P+7] + tail, 32),
        'stopped': ([P]*1025, 4),
        'backwards': ([500, 499] + list(range(500,515)), 16),
        'changed': (ramp + tail, 1),
        'bad_control': ([], 1),
        'skipped': ([P-9] + list(range(3,19)), 0),
    }
    meta['models'] = {}

    def run(*args, setup, **kw):
        case = args[2]

        def exercise(name):
            samples, flags = cases[name]
            accesses = []
            def init(m, released):
                if name == 'exclusive':
                    setup(m, released)
                else:
                    # Additional runs must not consume pair.regress's single-use alias trace.
                    def sync(cpu, addr, size, _):
                        assert released()
                        if addr == 0x2d40:
                            cpu.mem_write(pair.BASE, bytes(m.read_bytes(pair.RW, 65536)))
                        m.pc = m.r[14]
                    for addr in (0x2ce8, 0x2d40):
                        m.load(addr, bytes(4))
                        m.cpu.hook_add(pair.UC_HOOK_CODE, sync, begin=addr, end=addr)
                read, write = m.io_read, m.log_w
                def timer(a, size):
                    assert size == 4 and m.cpu.reg_read(UC_ARM_REG_CPSR) & 255 == 19
                    i = len(accesses)
                    accesses.append(a)
                    if i in (0, len(samples)+1):
                        assert a == 0x22810050
                        return 0 if name == 'bad_control' else CTRL[int(name == 'changed' and i != 0)]
                    assert a == 0x22810054
                    return samples[i-1]
                def deny(*args):
                    raise AssertionError('guest MMIO write')
                def leave(cpu, *args):
                    assert cpu.reg_read(UC_ARM_REG_CPSR) & 255 == 19
                    m.io_read, m.log_w = read, write
                def enter(cpu, *args):
                    assert released() and cpu.reg_read(UC_ARM_REG_CPSR) & 255 == 19
                    m.io_read, m.log_w = timer, deny
                    cpu.hook_add(pair.UC_HOOK_CODE, leave, begin=m.r[14], end=m.r[14])
                m.cpu.hook_add(pair.UC_HOOK_CODE, enter, begin=pair.BASE, end=pair.BASE)
            data = original(*args, setup=init, **kw)
            if case in ('normal','mbr'):
                assert len(accesses) == len(samples)+2
                result = decode(meta, data)
                assert struct.unpack_from('<I',data,73*4)[0] == flags
                split = next((i for i in range(1,len(samples)) if samples[i]<samples[i-1]),len(samples))
                assert result['before'] == tuple(samples[:split][-32:]) and result['after'] == tuple(samples[split:])
                assert result['terminal_hits'] == samples.count(P)
                assert result['repeats'] == sum(a==b for a,b in zip(samples,samples[1:]))
                assert result['terminal_repeats'] == sum(a==b==P for a,b in zip(samples,samples[1:]))
                if case == 'normal':
                    meta['models'][name] = result
                    (out/f'MODEL-ONLY-{name}.bin').write_bytes(data)
                    if name == 'exclusive':
                        meta['simulation'] = result
                        negatives(meta, data)
            return data

        if case == 'normal':
            for name in cases:
                if name != 'exclusive':
                    exercise(name)
        return exercise('exclusive')

    pair.run = run
    try:
        return pair.regress(out, body, symbols, test, True)
    finally:
        pair.run = original


def negatives(meta, data):
    bad = [data[:-1], data[:-1]+bytes([data[-1]^1])]
    for i in (2,4,16,17,28,34,35,64,65,66,67,68,69,70,71,72,73,74,76,77,78,79,111):
        w = list(struct.unpack('<128I', data))
        w[i] ^= 0x80000000
        w[-1] = -sum(w[:-1]) & 0xffffffff
        bad.append(struct.pack('<128I', *w))
    for report in bad:
        try:
            decode(meta, report)
        except ValueError:
            continue
        raise AssertionError('invalid report accepted')
    meta['negative_reports'] = len(bad)


if __name__ == '__main__':
    if len(sys.argv)==4 and sys.argv[1]=='decode':
        result = decode(json.loads(Path(sys.argv[2]).read_bytes()), Path(sys.argv[3]).read_bytes())
        print(json.dumps(result))
        sys.exit(0 if result['ok'] else 2)
    elif len(sys.argv)==1 and __debug__:
        import pair
        root = pair.ROOT/'out/timer-edge'/secrets.token_hex(4)
        root.mkdir(parents=True)
        bsp = pair.SDK/'bsp'
        extra = ['-I'+str(bsp/'include'), bsp/'timer/m1_timer_channel.c',
                 '-ffunction-sections','-fdata-sections','-Wl,--gc-sections']
        window.build(pair, root, 'edge', guest=HERE/'edge.c', extra=extra, verify=verify)
    else:
        raise SystemExit('use python -B edge.py [decode MANIFEST.json LCDFAT.BIN]')

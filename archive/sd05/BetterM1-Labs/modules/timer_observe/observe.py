"""Build a channel 5 read-only guest and verify its exact paired image."""
import json
from pathlib import Path
import secrets
import struct
import sys

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE.parent / d) for d in ('irq_window', 'cdc_physical')]
import window


def decode(meta, data):
    w = struct.unpack('<128I', data)
    tag = meta['tag']
    if (meta['profile'] != 'observe' or not tag or sum(w) & 0xffffffff or
            w[:5] != (0x54414644, 1, 0, 0, tag) or not w[5] or not 0 < w[6] <= 65535 or
            not (w[7] == w[8] == w[30] and 0 < w[30] <= 1024) or not w[9] or w[10] or
            not 0 < w[13] < 1200000 or w[16:20] != (meta['crc'], meta['size'], 0, 3) or
            w[24:30] != (0, meta['size'], 0, 2, 0x015e4000, 2) or
            w[31:36] != (0, 0x32475845, 1, 0x454c4601, 1) or
            w[64:67] != (0x354d4954, tag, 0x415f4000) or w[69] != 0x13 or
            w[67] not in (0xb71b0010, 0xb71b0050)):
        raise ValueError('invalid host, guest or control')
    counts, delta = w[70:102:2], w[71:102:2]
    if (max(counts) >= window.PERIOD or not w[68] or sum(delta) != w[68] or
            max(delta) > window.PERIOD//2 or delta[0] or
            any((b-a) % window.PERIOD != d for a,b,d in zip(counts, counts[1:], delta[1:]))):
        raise ValueError('invalid timer samples')
    return dict(channel=5, control=hex(w[67]), counts=counts, delta=delta, total=w[68])


def verify(pair, out, body, symbols, test, meta):
    original = pair.run
    def run(*args, setup, **kw):
        accesses = []
        def init(m, released):
            setup(m, released)
            read, write = m.io_read, m.log_w
            def timer(a, size):
                assert size == 4 and a == (0x22810050,0x22810054,0x22810050)[len(accesses)%3]
                accesses.append(a)
                if a == 0x22810050:
                    return 0xb71b0010
                return (window.PERIOD-60 + (len(accesses)//3)*12) % window.PERIOD
            def deny(*args):
                raise AssertionError('guest MMIO write')
            def leave(*args):
                m.io_read, m.log_w = read, write
            def enter(cpu, *args):
                assert released()
                m.io_read, m.log_w = timer, deny
                cpu.hook_add(pair.UC_HOOK_CODE, leave, begin=m.r[14], end=m.r[14])
            m.cpu.hook_add(pair.UC_HOOK_CODE, enter, begin=pair.BASE, end=pair.BASE)
        data = original(*args, setup=init, **kw)
        if args[2] in ('normal','mbr'):
            result = decode(meta, data)
            assert len(accesses)==48 and result['total']==180
            meta['simulation'] = result
            (out/'MODEL-ONLY.bin').write_bytes(data)
            for i in (4, 34, 35, *range(64,102)):
                words = list(struct.unpack('<128I', data))
                words[i] ^= 1
                words[-1] = -sum(words[:-1]) & 0xffffffff
                try:
                    decode(meta, struct.pack('<128I', *words))
                except ValueError:
                    continue
                raise AssertionError(i)
        return data
    pair.run = run
    try:
        return pair.regress(out, body, symbols, test, True)
    finally:
        pair.run = original


if __name__ == '__main__':
    if len(sys.argv)==4 and sys.argv[1]=='decode':
        print(json.dumps(decode(json.loads(Path(sys.argv[2]).read_bytes()), Path(sys.argv[3]).read_bytes())))
    elif len(sys.argv)==1 and __debug__:
        import pair
        root = pair.ROOT/'out/timer-observe'/secrets.token_hex(4)
        root.mkdir(parents=True)
        bsp = pair.SDK/'bsp'
        extra = ['-I'+str(bsp/'include'), bsp/'timer/m1_timer_channel.c', bsp/'timer/m1_timer_source.c',
                 '-ffunction-sections','-fdata-sections','-Wl,--gc-sections','-lgcc']
        window.build(pair, root, 'observe', guest=HERE/'observe.c', extra=extra, verify=verify)
    else:
        raise SystemExit('use python -B observe.py [decode MANIFEST.json LCDFAT.BIN]')

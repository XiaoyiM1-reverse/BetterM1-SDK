"""Build the paired f2 USB policy experiment; validate exact ARM code offline."""
import json
from pathlib import Path
import secrets
import struct
import sys

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE.parent / d) for d in ('irq_window', 'cdc_physical')]
import window

PLUG, UNPLUG, OLD, MODE, DELAY = 0xb1c40, 0xb1cc8, 0xe92d4010, 0xc146184c, 0x1967ec
VIEW = 0x40000000


def decode(meta, data):
    w = struct.unpack('<128I', data)
    tag = meta['tag']
    if (sum(w) & 0xffffffff or not tag or meta['profile'] != 'usb-gate' or
            w[:5] != (0x54414644, 1, 0, 0, tag) or
            w[16:20] != (meta['crc'], meta['size'], 0, 3) or
            w[31:36] != (0, 0x32475845, 1, 0x454c4601, 1) or
            w[64:67] != (0x31475355, tag, 0x415f4000)):
        raise ValueError('report checksum, host status or build identity')
    mode, plug_word, unplug_word, plugs, unplugs, installed, final_mode, p, u, error, calls, pending, cpsr = w[67:80]
    if (installed not in (0,1) or pending not in (0,1) or calls > 450 or error > 4 or
            ((not installed) != (error == 1)) or (installed and (mode or
            (plug_word, unplug_word) != (OLD, OLD) or cpsr != 0x13)) or
            (installed and error != 4 and (p,u) != (OLD,OLD)) or
            (not installed and any((plugs,unplugs,calls,pending,p,u,cpsr)))):
        raise ValueError('gate report inconsistent')
    return dict(tag=tag, error=error, installed=bool(installed), plug_events=plugs,
                unplug_events=unplugs, delay_calls=calls, pending=bool(pending),
                final_mode=final_mode, restored=bool(installed and (p,u)==(OLD,OLD)),
                candidate_pass=bool(installed and not error and plugs and unplugs and not pending and not final_mode))


def verify(pair, out, body, symbols, test, meta):
    import check_lab2d_storage as base
    original, oem = pair.run, base.OEM
    base.OEM = tuple(a for a in oem if a != DELAY)
    def run(*args, setup, **kw):
        case = args[2]
        waits = []
        def init(m, released):
            setup(m, released)
            for a in (PLUG, UNPLUG):
                m.load(a, struct.pack('<I', OLD))
                m.load(VIEW+a, struct.pack('<I', OLD if case != 'mbr' or a != UNPLUG else 0))
            m.load(DELAY, bytes(4))
            def sync(cpu, addr, size, arg):
                for a in (PLUG,UNPLUG):
                    cpu.mem_write(a, bytes(cpu.mem_read(VIEW+a,4)))
            def delay(cpu, addr, size, arg):
                assert released() and m.r[0] == 10
                sync(cpu, addr, size, arg)
                waits.append(addr)
                m.r[0]=0
                m.pc = (PLUG, UNPLUG)[len(waits)-1] if len(waits)<=2 else m.r[14]
            m.cpu.hook_add(pair.UC_HOOK_CODE, delay, begin=DELAY, end=DELAY)
        data=original(*args, setup=init, **kw)
        if case in ('normal','mbr'):
            result=decode(meta,data)
            if case=='normal':
                assert result['candidate_pass'] and len(waits)==2, result
                meta['simulation']=result
                (out/'MODEL-ONLY.bin').write_bytes(data)
            else:
                assert result['error']==1 and not result['installed'] and not waits, result
        return data
    pair.run=run
    try:
        return pair.regress(out,body,symbols,test,True)
    finally:
        pair.run, base.OEM=original, oem


if __name__=='__main__':
    if len(sys.argv)==4 and sys.argv[1]=='decode':
        print(json.dumps(decode(json.loads(Path(sys.argv[2]).read_bytes()),Path(sys.argv[3]).read_bytes()),indent=2))
    elif len(sys.argv)==1 and __debug__:
        import pair
        root=pair.ROOT/'out/usb-gate'/secrets.token_hex(4)
        root.mkdir(parents=True)
        window.build(pair,root,'usb-gate',guest=HERE/'gate.c',host_extra=('-DUSB_GATE_REPORT',),verify=verify)
    else:
        raise SystemExit('gate.py [decode MANIFEST.json LCDFAT.BIN]')

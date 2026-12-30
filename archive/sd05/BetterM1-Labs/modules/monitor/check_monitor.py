"""Run the packaged MON-01 guest through the storage and hosted USB models."""
import struct

from unicorn import UC_HOOK_CODE

import check_active
from monitor_bus import Device, REQUESTS


def verify(pair, out, body, symbols, test, meta):
    import check_lab2d_storage as base
    from active import decode

    if not __debug__:
        raise RuntimeError('enable Python assertions')
    original, oem = pair.run, base.OEM
    cases = meta['active_cases'] = {}

    def run(*args, setup, **kwargs):
        case = args[2]
        device = None

        def init(m, released):
            nonlocal device
            setup(m, released)
            device = Device(m, case, released)
            m.cpu.hook_add(UC_HOOK_CODE, device.monitor, begin=pair.BASE, end=pair.BASE + 65535)

        data = original(*args, setup=init, **kwargs)
        if case not in ('normal', 'mbr'):
            return data

        g = device.report()
        assert struct.unpack('<128I', data)[64:127] == g
        result = decode(meta, data)
        host = device.host
        assert device.state.get('complete') and not device.running and not device.done, result
        assert not host.pending and not host.stream and len(host.heartbeats) >= 2
        assert host.responses == [kind | 0x80 for kind, _, _ in REQUESTS]
        assert host.logs == 1
        assert g[12] == 0 and g[50:52] == (8, 0) and not g[62], result
        assert g[53:57] == (1, 7, 1, 1) and g[57:59] == (host.rx, host.tx), result
        assert device.clocks == check_active.INITIAL and result['restored']
        for address in (check_active.PLUG, check_active.UNPLUG):
            assert device.read_bytes(check_active.VIEW + address, 4) == struct.pack('<I', check_active.OLD)
        assert device.shadow[0x114] & 1 and not device.shadow[0x330] & 1
        assert not device.shadow[0x100] & 0x34
        speed = 'hs' if case == 'mbr' else 'fs'
        cases[speed] = dict(stage=g[50], error=g[12], isolation=g[62], guest_polls=g[52],
                            max_masked_instructions=device.longest, packet=host.packet,
                            rx=host.rx, tx=host.tx, heartbeat_ms=host.heartbeats,
                            responses=host.responses, logs=host.logs, restored=result['restored'])
        if case == 'normal':
            meta['simulation'] = result
            (out / 'MODEL-ONLY.bin').write_bytes(data)
        return data

    pair.run = run
    base.OEM = tuple(a for a in oem if a != check_active.DELAY)
    try:
        results = pair.regress(out, body, symbols, test, True)
        assert set(cases) == {'fs', 'hs'}
        return results
    finally:
        pair.run, base.OEM = original, oem

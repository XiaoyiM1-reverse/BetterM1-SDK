"""Run actual ARM guests through the existing hosted model, with clock faults."""
from sweep import PERIOD, PROFILES, YIELD_MAX, decode, negatives, words

CLOCK, CONTROL, DLY = 0x22810054, 0x22810050, 0x1967ec
FAULTS = {
    'initial-control': (0, 'control'),
    'invalid-start': (2, 'start'),
    'invalid-sample': (2, 'sample'),
    'control-change': (2, 'sample'),
    'overshoot': (2, 'budget'),
    'backward': (2, 'budget'),
    'stuck': (2, 'stalled'),
    'poll-cap': (2, 'poll-limit'),
    'yield-start': (2, 'yield-start'),
    'yield-return': (2, 'yield-rc'),
    'yield-end': (2, 'yield-end'),
    'yield-zero': (2, 'yield-interval'),
    'yield-late': (2, 'yield-interval'),
    'yield-cpsr': (2, 'yield-state'),
}


def simulate(pair, out, body, symbols, test, meta):
    import check_lab2d_storage as base
    from unicorn.arm_const import UC_ARM_REG_CPSR
    table = PROFILES[meta['profile']]
    original_run, original_oem = pair.run, base.OEM

    def run(*args, setup, **kw):
        case = args[2]

        def exercise(fault):
            target, expected = (1, 'sample') if fault == 'terminal-trace' else FAULTS.get(fault, (0, 'ok'))
            if target and len(table)==1:
                target = 1
            masked_reads, yields = [], []
            def init(m, released):
                if fault is None:
                    setup(m, released)
                else:
                    # Original pair.regress setup has a single-use alias trace.
                    alias_calls = []
                    def sync(cpu, addr, size, _):
                        assert released()
                        alias_calls.append(addr)
                        if addr == 0x2d40:
                            assert alias_calls == [0x2ce8, 0x2ce8, 0x2d40]
                            cpu.mem_write(pair.BASE, bytes(m.read_bytes(pair.RW, 65536)))
                        m.pc = m.r[14]
                    for addr in (0x2ce8, 0x2d40):
                        m.load(addr, bytes(4))
                        m.cpu.hook_add(pair.UC_HOOK_CODE, sync, begin=addr, end=addr)

                tick = PERIOD-600
                read, write = m.io_read, m.log_w
                previous_masked = False
                unmasked_reads = 0

                def status():
                    return m.cpu.reg_read(UC_ARM_REG_CPSR) & 255

                def timer(address, size):
                    nonlocal tick, previous_masked, unmasked_reads
                    assert size == 4 and address in (CONTROL, CLOCK) and released()
                    if address == CONTROL:
                        if fault == 'initial-control' or (fault == 'control-change' and
                                len(masked_reads) == target and masked_reads[-1] == 2):
                            return 0
                        return read(address, size)
                    if status() == 0xd3:
                        if not previous_masked:
                            masked_reads.append(0)
                            unmasked_reads = 0
                        previous_masked = True
                        masked_reads[-1] += 1
                        phase, sample = len(masked_reads), masked_reads[-1]
                        if phase == target:
                            if fault == 'terminal-trace':
                                # Synthetic interpolation; only the endpoints are observed.
                                return min(12000000, 8512286 + (sample-1)*12000, 11999997 if sample <= 292 else 12000000)
                            if (fault, sample) in (('invalid-start', 1), ('invalid-sample', 2)):
                                return PERIOD
                            if sample > 1 and fault in ('backward', 'overshoot', 'stuck', 'poll-cap'):
                                step = {'backward': -1, 'overshoot': 120001 if len(table)==1 else table[phase-1][1]+1,
                                        'stuck': 0, 'poll-cap': int((sample-1) % 255 == 0)}[fault]
                                tick = (tick+step) % PERIOD
                                return tick
                    else:
                        assert status() == 0x13
                        previous_masked = False
                        unmasked_reads += 1
                        if len(masked_reads) == 1 and unmasked_reads == 1:
                            tick = PERIOD-600  # Exercise wrap across dly_tsk too.
                        if len(masked_reads) == target:
                            if (fault, unmasked_reads) in (('yield-start', 1), ('yield-end', 2)):
                                return PERIOD
                            if fault == 'yield-zero' and unmasked_reads == 2:
                                return tick
                    step = 12000 if status()==0xd3 and table[phase-1][0]>=100000 else 120
                    if len(table)==1 and status()==0xd3 and sample==1:
                        step = 120
                    tick = (tick+step) % PERIOD
                    return tick

                def delay(cpu, addr, size, _):
                    nonlocal tick
                    assert released() and status() == 0x13 and m.r[0] == 1 and unmasked_reads == 1
                    phase = len(masked_reads)
                    assert phase == len(yields)+1
                    yields.append(phase)
                    duration = 12000
                    if phase == target:
                        if fault == 'yield-zero':
                            duration = 0
                        if fault == 'yield-late':
                            duration = YIELD_MAX
                        if fault == 'yield-cpsr':
                            cpu.reg_write(UC_ARM_REG_CPSR, cpu.reg_read(UC_ARM_REG_CPSR) | 0x80)
                    tick = (tick+duration) % PERIOD
                    m.r[0], m.pc = int(fault == 'yield-return' and target == phase), m.r[14]

                def no_write(*_):
                    raise AssertionError('guest MMIO write')

                def leave(cpu, addr, size, _):
                    assert status() == 0x13
                    m.io_read, m.log_w = read, write

                def enter(cpu, addr, size, _):
                    assert released() and status() == 0x13
                    m.io_read, m.log_w = timer, no_write
                    cpu.hook_add(pair.UC_HOOK_CODE, leave, begin=m.r[14], end=m.r[14])

                m.load(DLY, bytes(4))
                for addr, hook in ((pair.BASE, enter), (DLY, delay)):
                    m.cpu.hook_add(pair.UC_HOOK_CODE, hook, begin=addr, end=addr)

            data = original_run(*args, setup=init, **kw)
            if case not in ('normal', 'mbr'):
                return data
            result = decode(meta, data)
            expected_successes = (target-1 if target else 0) if fault else len(table)
            assert len(result['stages']) == expected_successes
            assert all(r['masked_ticks'] == r['target_us']*12 and r['yield_ticks'] == 12120
                       for r in result['stages'])
            assert result['fault'] == expected and result['failed_stage'] == (target or None)
            assert len(masked_reads) == (target if fault else len(table))
            assert len(yields) == expected_successes + int(bool(fault and fault in
                ('yield-return', 'yield-end', 'yield-zero', 'yield-late', 'yield-cpsr')))
            if fault:
                if fault == 'terminal-trace':
                    assert result['fault_row'] == [0x13d30013, 8512286, 12000000, 3487711, 292, 0, 0, 0]
                if fault == 'stuck':
                    assert masked_reads[-1] == 257
                if fault == 'poll-cap':
                    assert masked_reads[-1] == table[target-1][2]+1
                if fault == 'yield-return':
                    (out/'MODEL-FAULT.bin').write_bytes(data)
                return dict(stage=target, fault=expected, masked_samples=masked_reads, yields=len(yields))
            if case == 'normal':
                w = words(data)
                assert (w[73] == w[72] if len(table)==1 else w[73] < w[72]) and w[77] < w[76], 'expected masked and yield clock wrap'
                meta['simulation'] = result
                meta['negative_reports'] = negatives(meta, data)
                (out/'MODEL-ONLY.bin').write_bytes(data)
            return data

        if case == 'normal':
            meta['fault_models'] = {fault: exercise(fault) for fault in FAULTS
                                    if len(table)!=1 or fault!='poll-cap'}
            if meta['profile'] == 'single-10s':
                meta['fault_models']['terminal-trace'] = exercise('terminal-trace')
        return exercise(None)

    base.OEM = tuple(addr for addr in original_oem if addr != DLY)
    pair.run = run
    try:
        return pair.regress(out, body, symbols, test, True)
    finally:
        pair.run, base.OEM = original_run, original_oem

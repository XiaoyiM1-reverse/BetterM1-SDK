"""Run the paired HOSTED-03 image, not a service-stub ELF. No physical I/O."""
import struct

from unicorn import UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_CPSR

from hosted import DELAY, OLD, PLUG, UNPLUG, VIEW
import bus

USB, IRQ, TICK, REPORT = 0x21000000, 0x22800000, 0x415ca5b4, 0x415ee000
CLOCK = 0x300b0000
BLOCKED = {'aux8':8,'aux16':16,'aux_all':62,'gate':64,'unknown':128,
           'invalid':0xffffffff,'irq_clock':8,'late_aux':8}
# Include unrelated bits and one already-enabled gate to test selective restoration.
INITIAL = {CLOCK: 0, 0x300021b0: 0x12, 0x30089080: 4, 0x30002260: 8,
           0x300022a4: 2, 0x300b0038: 8, 0x30002270: 4}


class Isolated(Exception):
    """The guest has yielded twice in quarantine without returning to the host."""


class Device:
    """Interpose on bus.install's mappings; keep USB transactions in the shared model."""
    def __init__(self, m, case, fault, released):
        self.m, self.fault, self.released = m, fault, released
        self.cpu = self  # bus.install registers its MMIO handlers through this adapter
        self.io_read, self.read_bytes = m.io_read, m.read_bytes
        self.reg_read, self.mem_write = m.cpu.reg_read, m.cpu.mem_write
        self.clocks = INITIAL.copy()
        self.shadow = {}
        self.state, self.echo = {'idle_test':fault in ('config_gap','all_gap','dar_loss','dar_reject','idle_get','string','late','resync','orphan','together','no_read_end','cx_fail','cx_abort','addr_timeout','config_timeout'),
                                 'string_test':fault!='idle_get','variant':'stale' if fault=='orphan' else fault}, {}
        self.irq = fault == 'irq_before'
        self.injected = self.irq_seen = False
        self.waits = self.holds = self.tick = 0
        self.timer = 11998200  # first sample 11999400, then wrap during the probe
        self.running = False
        self.masked = self.longest = self.writes = 0
        bus.install(self, case, self.echo, self.state)
        m.cpu.mmio_map(IRQ, 4096, self.irq_read, None, self.forbidden, None)
        for addr, value in ((PLUG, OLD), (UNPLUG, OLD), (VIEW+PLUG, OLD), (VIEW+UNPLUG, OLD),
                            (TICK, 0), (0xc15cb3a8, 0xffffffff), (0xc15cb7b4, 0),
                            (0xc159c314, 0), (0xc14de474, IRQ), (DELAY, 0)):
            m.load(addr, struct.pack('<I', value))
        m.cpu.hook_add(UC_HOOK_CODE, self.delay, begin=DELAY, end=DELAY)
        old_read = m.io_read
        def timer(addr, size):
            if addr == 0x22810054 and self.running:
                assert m.cpu.reg_read(UC_ARM_REG_CPSR) & 255 == 0x13
                step = 120000 if self.fault == 'stuck' and self.injected else 1200
                if self.state.get('idle'): step=120000
                if self.fault!='timer_stop': self.timer = (self.timer + step) % 12000000
                return self.timer
            return old_read(addr, size)
        m.io_read = timer

    def report(self):
        return struct.unpack('<63I', self.read_bytes(REPORT, 252))

    def monitor(self, cpu, addr, size, _):
        if not self.running:
            assert self.released()
            self.running = True
            ret = self.m.r[14]
            cpu.hook_add(UC_HOOK_CODE, self.leave, begin=ret, end=ret)
        mode = cpu.reg_read(UC_ARM_REG_CPSR) & 255
        assert mode in (0x13, 0xd3), (hex(addr), hex(mode))
        self.masked = self.masked + 1 if mode != 0x13 else 0
        self.longest = max(self.longest, self.masked)
        assert self.masked <= 256, ('extended interrupt mask', hex(addr))

    def leave(self, cpu, addr, size, _):
        assert cpu.reg_read(UC_ARM_REG_CPSR) & 255 == 0x13
        self.running = False

    def forbidden(self, *args):
        raise AssertionError('unexpected interrupt controller write')

    def irq_read(self, cpu, off, size, _):
        assert off in (8, 40) and size == 4
        self.irq_seen |= self.irq
        return (1 << 20) if self.irq else 0

    def mmio_map(self, page, length, read, rp, write, wp):
        def access(cpu, off, size, _):
            assert self.released() and size == 4
            if page != USB:
                return self.clocks[page+off]
            assert self.clocks[CLOCK] & 64 and not self.irq
            value = read(cpu, off, size, rp)
            if off==0x14c and self.report()[52]==1:
                self.init_samples=struct.unpack('<9I',self.read_bytes(REPORT+380,36))
            if self.fault and self.fault.startswith('warm'):
                if off==0x100 and off not in self.shadow:
                    self.injected=True
                    return 0xf424 if self.fault=='warm_irq' else 0xf420
                if off==0x114 and off not in self.shadow:
                    return 0 if self.fault=='warm_link' else 1
                if off==0x310 and self.fault=='warm_dma': return 1
            if self.fault=='slow_reset' and off==0x100 and self.shadow.get(off,0)&16 and not self.injected:
                self.injected=True
                return value|16
            if ((self.fault == 'busy' and off == 0x310) or
                    (self.fault == 'enabled' and off == 0x330) or
                    (self.fault == 'stuck' and off == 0x300 and self.shadow.get(off, 0) & 1) or
                    (self.fault == 'stale' and off == 0x328)):
                self.injected = True
                return value | 1
            if self.fault == 'reset' and off == 0x100 and self.shadow.get(off, 0) & 16:
                self.injected = True
                return value | 16
            return value

        def store(cpu, off, size, value, _):
            assert self.released() and size == 4 and not self.irq
            self.writes += 1
            if page != USB:
                addr = page + off
                assert value & INITIAL[addr] == INITIAL[addr]
                if self.fault == 'restore' and addr == CLOCK and self.clocks[addr] & 64 and not value & 64:
                    self.injected = True
                    return
                self.clocks[addr] = value
                return
            assert self.clocks[CLOCK] & 64
            if off==0x100 and value&16 and self.fault=='warm_clear': value &= ~32
            self.shadow[off] = value
            write(cpu, off, size, value, wp)
        self.m.cpu.mmio_map(page, length, access, None, store, None)

    def delay(self, cpu, addr, size, _):
        m = self.m
        assert self.released() and cpu.reg_read(UC_ARM_REG_CPSR) & 255 == 0x13
        amount = m.r[0]
        assert amount in (1, 10, 1000)
        # Fast-forward the synthetic deadline only once the host has verified the echo.
        settling = amount==1 and self.report()[32] and not self.report()[34]
        pause=settling and (self.fault=='tick_stop' or (self.fault=='replay' and not self.injected))
        if pause: self.injected=True
        self.tick += (0 if pause else amount) + (120000 if self.state.get('complete') else 0)
        m.w32(TICK, self.tick)
        m.r[0], m.pc = 0, m.r[14]
        if settling and self.fault=='delay_error': m.r[0]=0xfffffffe
        if settling and self.fault=='retry' and not self.injected:
            self.injected=True
            m.r[0]=0xfffffffe
        if amount == 1000:
            self.holds += 1
            assert self.report()[50] == 9 and self.clocks[CLOCK] & 64
            assert all(self.read_bytes(VIEW+a, 4)[3] == 0xea for a in (PLUG, UNPLUG))
            if self.holds == 2:
                raise Isolated()
            return
        def trigger(a):
            branch = self.read_bytes(VIEW+a, 4)
            assert branch[3] == 0xea
            cpu.mem_write(a, branch)
            m.pc = a
        if amount == 10:
            self.waits += 1
            if self.waits == 2:
                self.clocks[CLOCK] = BLOCKED.get(self.fault, 8 if self.fault=='pulse' else 0)
                if self.fault=='late_aux': self.clocks[CLOCK]=0
            if self.waits==3 and self.fault=='irq_clock': self.irq=True
            if self.fault in ('replay','late_irq','reopen'):
                if self.waits==2: self.clocks[CLOCK]=0x7e
                if self.waits==3:
                    self.tick+=25; m.w32(TICK,self.tick); self.clocks[CLOCK]=0
            if self.waits == 3:
                trigger(PLUG)
        elif self.report()[6] and not self.report()[34]:
            if self.fault=='late_irq': self.irq=True
            if self.fault=='reopen':
                self.clocks[CLOCK]=0x7e if self.m.read_bytes(REPORT+76*4,4)[0]==1 and not self.injected else 0
                if self.clocks[CLOCK]: self.injected=True
            if self.fault=='late_aux': self.clocks[CLOCK]=8
            if self.fault=='pulse': self.clocks[CLOCK]=0
        elif self.report()[52] and not self.injected:
            if self.fault == 'irq_during':
                self.irq = self.injected = True
            elif self.fault == 'unplug':
                self.injected = True
                trigger(UNPLUG)


def verify(pair, out, body, symbols, test, meta):
    import check_lab2d_storage as base
    from active import decode, samples as decode_samples
    if not __debug__:
        raise RuntimeError('enable Python assertions')
    original, oem = pair.run, base.OEM
    cases = meta['active_cases'] = {}

    def run(*args, setup, **kwargs):
        case = args[2]
        def exercise(fault):
            def init(m, released):
                nonlocal device
                if not fault:
                    setup(m, released)
                else:
                    # pair.regress has a single-use alias trace per volume.
                    def sync(cpu, addr, size, _):
                        assert released()
                        if addr == 0x2d40:
                            cpu.mem_write(pair.BASE, m.read_bytes(pair.RW, 65536))
                        m.pc = m.r[14]
                    for a in (0x2ce8, 0x2d40):
                        m.load(a, bytes(4))
                        m.cpu.hook_add(UC_HOOK_CODE, sync, begin=a, end=a)
                device = Device(m, case, fault, released)
                device.saves=[]
                def save(cpu,addr,size,arg):
                    if m.r[2]==512:
                        device.saves.append(m.read_bytes(m.r[1],512))
                m.cpu.hook_add(UC_HOOK_CODE,save,begin=0x290d0,end=0x290d0)
                m.cpu.hook_add(UC_HOOK_CODE, device.monitor, begin=pair.BASE, end=pair.BASE+65535)
            device = None
            try:
                data = original(*args, setup=init, **kwargs)
            except Isolated:
                data = None
            if case not in ('normal', 'mbr'):
                return data
            g = device.report()
            assert g[:2] == (0x33475355, meta['tag']), g
            if data is None:
                assert fault and device.injected, (fault, g)
                reason = {'irq_during': 1, 'stuck': 2, 'busy': 3, 'stale': 3,
                          'enabled': 3, 'reset': 3, 'restore': 3,'warm_irq':3,'warm_link':3,'warm_dma':3}[fault]
                if fault.startswith('warm'): assert not device.shadow and not g[52]
                assert g[12] == 14 and g[50] == 9 and g[62] == reason, (fault, g)
                assert len(device.saves)==1,(fault,len(device.saves))
                snapshot=decode(meta,device.saves[0])
                assert snapshot['stage']=='isolated'
                meta.setdefault('isolated_reports',{})[fault]=snapshot['branches']
                if fault == 'irq_during':
                    assert device.irq_seen and g[52]
                elif fault == 'stuck':
                    assert g[52] and device.shadow[0x330] & 1 and not device.echo
                elif fault == 'restore':
                    assert g[35] == 4 and device.echo[case]['bytes_echoed'] == 1025
                else:
                    assert not g[52] and not device.echo
                    assert g[34] == (4 if fault == 'reset' else 3)
            else:
                assert struct.unpack('<128I', data)[64:127] == g
                result = decode(meta, data)
                assert device.clocks == {**INITIAL,CLOCK:BLOCKED.get(fault,0)} and g[15] == 19 and g[10:12] == (OLD, OLD), g
                assert all(device.read_bytes(VIEW+a, 4) == struct.pack('<I', OLD) for a in (PLUG, UNPLUG))
                if fault in BLOCKED:
                    trace=result['clock_trace']
                    assert not device.writes and g[12]==11 and g[6]==1 and not g[34] and not g[52],g
                    assert trace['first_change']==hex(BLOCKED[fault]) and trace['changes']==1,trace
                    assert trace['callback']==hex(0 if fault=='late_aux' else BLOCKED[fault]),trace
                    if fault=='irq_clock': assert g[17]&48==48
                    else: assert trace['conflict']==hex(BLOCKED[fault])
                elif fault in ('tick_stop','timer_stop','delay_error','late_irq'):
                    expected={'tick_stop':10,'timer_stop':10,'delay_error':15,'late_irq':11,'reopen':11}
                    assert not device.writes and g[12]==expected[fault] and not g[34],(fault,g)
                elif fault == 'irq_before':
                    assert device.irq_seen and not device.writes and g[12] == 11, g
                elif fault == 'unplug':
                    assert device.injected and g[7] == 1 and not g[14] and not device.echo, g
                    assert not g[12] and g[50:53] == (8, 0, 8), g
                elif fault=='lifecycle':
                    path=result['branches']['path']
                    assert not g[12] and g[53:59]==(1,11,1,1,1025,1025) and device.echo[case]['bytes_echoed']==1025,result
                    # The one-shot DTR marker may fall in the discarded middle; g[56] above is sticky.
                    assert result['branches']['overflow'] and path.endswith('81 82 90 E0'),path
                    assert all(code in path.split() for code in ('D1','D2','D4','D5','D7')),path
                    meta['lifecycle']=result
                elif fault in ('line_fail','line_abort'):
                    assert result['cdc_rc']==-3 and result['board']['samples']['dcd']==('A7' if fault=='line_fail' else 'A8') and not device.echo,result
                elif fault in ('dar_reject','dar_loss','addr_timeout','config_timeout','cx_fail','cx_abort'):
                    s=result['board']['samples']
                    assert g[12]==13 and result['cdc_rc']==-3 and s['dcd']=={'cx_fail':'A7','cx_abort':'A8','dar_reject':'CF'}.get(fault,'AB'),result
                    if fault=='dar_loss': assert result['config']['blocked']=='0x20' and result['config']['ctrl_done']==36,result
                    if fault=='dar_reject': assert result['config']['after']=='0x7',result
                    assert not s['deferred'] and not device.echo and not g[62]
                    meta.setdefault('strict',{})[fault]=s
                elif device.state['idle_test']:
                    assert not g[12] and g[53:59]==(1,11 if fault=='idle_get' else 12,1,1,1025,1025),g
                    s=result['board']['samples']
                    assert device.echo[case]['bytes_echoed']==1025
                    if fault=='together': assert s['paths']==dict(B0=8,B1=0,B2=0,B3=0),s
                    else: assert s['paths'][{'late':'B1','resync':'B2'}.get(fault,'B3')]==1,s
                    if fault=='orphan': assert 'BC' in result['branches']['path']
                    if fault!='idle_get': assert s['recent'][1]=='800602030904ff00',s
                    meta.setdefault('recovery',{})[fault]=s
                    if fault in ('config_gap','all_gap'):
                        assert 'C4' not in result['branches']['path'] and result['config']==dict(before='0x7',after='0x87',last_check='0x87',blocked='0x0',ctrl_done=36),result
                        meta.setdefault('config_cases',{})[fault]=result['config']
                else:
                    assert fault in (None,'pulse','replay','retry','slow_reset','reopen','warm','warm_clear') and g[12] == 0 and g[50:52] == (8, 0), (fault, g)
                    if fault in ('warm','warm_clear'):
                        readings=decode_samples(device.init_samples)
                        assert readings['pre_reset']==dict(main='0xf420',phy='0x1') and '24' in result['branches']['path']
                        assert readings['reset_readback']['main']==('0xf400' if fault=='warm_clear' else '0xf420')
                        assert readings['post_connect']==dict(main='0xf420',phy='0x0')
                        meta.setdefault('warm_results',{})[fault]=result
                    if fault in ('retry','slow_reset','reopen'):
                        assert {'retry':'14','slow_reset':'41','reopen':'15'}[fault] in result['branches']['path']
                    if fault=='replay':
                        tr=result['clock_trace']
                        assert tr['first_change']=='0x7e' and tr['callback']=='0x0' and tr['callback_tick']-tr['change_tick']==35 and device.injected,tr
                    if fault=='pulse':
                        assert result['clock_trace']['changes']==2 and result['clock_trace']['callback']=='0x8'
                    assert g[18] and g[52] and g[53:59] == (1, 7, 1, 1, 1025, 1025), g
                    assert device.echo[case]['bytes_echoed'] == 1025
                    if case == 'normal' and not fault:
                        meta['simulation'] = result
                        (out/'MODEL-ONLY.bin').write_bytes(data)
                if g[52]:
                    assert g[40]<11999400
                    assert g[18] == g[52] // 8
                    assert device.shadow[0x114] & 1 and not device.shadow[0x330] & 1
                    assert not device.shadow[0x100] & 0x34
            name = fault or ('hs' if case == 'mbr' else 'fs')
            cases[name] = dict(stage=g[50], error=g[12], isolation=g[62], guest_polls=g[52],
                               max_masked_instructions=device.longest, **device.echo.get(case, {}))
            return data
        if case == 'normal':
            for fault in ('lifecycle','line_fail','line_abort','config_gap','all_gap','dar_loss','dar_reject','addr_timeout','config_timeout','cx_fail','cx_abort','together','no_read_end',
                          'idle_get','string','late','resync','orphan','irq_before', 'irq_during', 'busy', 'enabled', 'stale', 'reset',
                          'stuck', 'restore', 'unplug', *BLOCKED, 'pulse','replay','tick_stop','timer_stop','delay_error','late_irq','reopen','retry','slow_reset','warm','warm_clear','warm_irq','warm_link','warm_dma'):
                exercise(fault)
        return exercise(None)

    pair.run = run
    base.OEM = tuple(a for a in oem if a != DELAY)
    try:
        return pair.regress(out, body, symbols, test, True)
    finally:
        pair.run, base.OEM = original, oem

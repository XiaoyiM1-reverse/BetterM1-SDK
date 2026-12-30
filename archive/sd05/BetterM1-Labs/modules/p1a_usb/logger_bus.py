"""Unicorn LOGGER host. Uses the same EP0, DMA and gate model as MON-01."""
from contextlib import ExitStack
from unittest.mock import patch

from unicorn import UC_HOOK_CODE
import check_active as active
import monitor_bus

PING = bytes(range(128))


class Host(monitor_bus.Host):
    def __init__(self, case):
        super().__init__(case)
        self.pending.extend(monitor_bus.encode(1, 1, b''))

    def frame(self, kind, seq, payload):
        if kind == 5:
            assert self.responses and self.responses[0] == 0x81
            assert seq == self.logs + 1 <= 1001, (seq, self.logs)
            suffix = f'seq={seq}' if seq <= 1000 else 'done=1000 dropped=0'
            assert payload == f'I/LOGGER   session=1 {suffix}\n'.encode(), payload
            self.logs += 1
            return
        if not self.responses:
            assert (kind, seq, payload) == (0x81, 1, b'LOGGER')
            self.pending.extend(monitor_bus.encode(2, 2, PING))
        else:
            assert len(self.responses) == 1 and (kind, seq, payload) == (0x82, 2, PING)
        self.responses.append(kind)


class Device(monitor_bus.Device):
    def mmio_map(self, page, length, read, rp, write, wp):
        if page != active.USB:
            return super().mmio_map(page, length, read, rp, write, wp)
        # Echo's 600-poll budget covers EP0 only here. After DTR keep the
        # bulk FIFO ready; no further resets/disconnects in this scenario.
        bulk = False
        polls = 0

        def access(cpu, off, size, arg):
            nonlocal bulk, polls
            if bulk and off == 0x14c:
                polls += 1
                assert polls <= 30000, (self.host.logs, self.host.responses)
                return 0
            value = read(cpu, off, size, arg)
            if off == 0x148 and value & (1 << 17):
                bulk = True
            return value

        super().mmio_map(page, length, access, rp, write, wp)

    def __init__(self, m, case, released):
        self.host = Host(case)
        self.done = self.drain = 0
        active.Device.__init__(self, m, case, None, released)

    def delay(self, *args):
        if self.host.logs == 1001 and len(self.host.responses) == 2 and not self.done:
            self.state['complete'] = True
        super().delay(*args)


def setup(m, released, case='normal'):
    if not __debug__:
        raise RuntimeError('enable Python assertions')
    cpu = m.cpu
    cleanup = ExitStack()
    hook, mapping = cpu.hook_add, cpu.mmio_map

    def add(*args, **kwargs):
        handle = hook(*args, **kwargs)
        cleanup.callback(cpu.hook_del, handle)
        return handle

    def install(page, size, *args):
        mapping(page, size, *args)
        cleanup.callback(cpu.mem_unmap, page, size)

    def enter(*args):
        assert released()
        device.running = True

    cleanup.callback(setattr, m, 'io_read', m.io_read)
    try:
        with patch.object(cpu, 'hook_add', add), patch.object(cpu, 'mmio_map', install):
            device = Device(m, case, released)
            add(UC_HOOK_CODE, enter, begin=0x015e4000, end=0x015e4000)
    except BaseException:
        cleanup.close()
        raise

    def report():
        with cleanup:
            h, g = device.host, device.report()
            assert not h.stream and not h.pending and not device.done
            assert h.logs == 1001 and h.responses == [0x81, 0x82], (h.logs, h.responses, g)
            assert device.clocks == active.INITIAL and g[10:12] == (active.OLD, active.OLD), g
            assert not g[12] and g[50:52] == (8, 0) and g[52], g
            assert device.shadow[0x114] & 1 and not device.shadow[0x330] & 1
            assert not device.shadow[0x100] & 0x34
            return dict(packet=h.packet, responses=h.responses, logs=h.logs, records=1000,
                        restored=True, rx=h.rx, tx=h.tx, polls=g[52])

    return report

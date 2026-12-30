"""MON-01 synthetic host: retain the hosted model's EP0, clock and IRQ checks."""
import struct
import zlib

import check_active
from unicorn.arm_const import UC_ARM_REG_CPSR

HEADER = struct.Struct('<2sBBHH')
CRC = struct.Struct('<I')
STATUS = struct.Struct('<IIII')
PING = bytes(range(128))
REQUESTS = ((1, 0x1234, b''), (2, 0xfffe, PING), (3, 0xffff, b''))


def encode(kind, seq, payload):
    assert len(payload) <= 128
    body = HEADER.pack(b'YL', 1, kind, seq, len(payload)) + payload
    return body + CRC.pack(zlib.crc32(body))


class Host:
    def __init__(self, case):
        self.packet = 512 if case == 'mbr' else 64
        self.pending = bytearray()
        self.stream = bytearray()
        self.rx = self.tx = self.logs = 0
        self.responses = []
        self.heartbeats = []

    def count(self):
        return min(self.packet, len(self.pending))

    def receive(self, data):
        self.tx += len(data)
        self.stream.extend(data)
        while len(self.stream) >= HEADER.size:
            magic, version, kind, seq, size = HEADER.unpack_from(self.stream)
            assert (magic, version) == (b'YL', 1) and size <= 128
            end = HEADER.size + size
            if len(self.stream) < end + CRC.size:
                return
            assert CRC.unpack_from(self.stream, end)[0] == zlib.crc32(self.stream[:end])
            payload = bytes(self.stream[HEADER.size:end])
            del self.stream[:end + CRC.size]
            self.frame(kind, seq, payload)

    def frame(self, kind, seq, payload):
        if kind == 5:
            assert payload == b'MON-01 ready\n'
            self.logs += 1
            return
        if kind == 4:
            ms, valid, crc, header = STATUS.unpack(payload)
            assert seq == len(self.heartbeats) + 1 and not crc and not header
            if not self.heartbeats:
                assert not self.rx and not valid and ms >= 1000
                self.pending.extend(encode(*REQUESTS[0]))
            else:
                assert ms - self.heartbeats[-1] >= 1000
                assert valid == len(REQUESTS) and len(self.responses) == valid
            self.heartbeats.append(ms)
            return
        i = len(self.responses)
        assert self.heartbeats and not self.pending and i < len(REQUESTS)
        req, expected_seq, _ = REQUESTS[i]
        assert (kind, seq) == (req | 0x80, expected_seq)
        if req == 3:
            ms, valid, crc, header = STATUS.unpack(payload)
            assert ms >= self.heartbeats[-1] and (valid, crc, header) == (i + 1, 0, 0)
        else:
            assert payload == (b'MON-01' if req == 1 else PING)
        self.responses.append(kind)
        if len(self.responses) < len(REQUESTS):
            self.pending.extend(encode(*REQUESTS[len(self.responses)]))


class Device(check_active.Device):
    def __init__(self, m, case, released):
        self.host = Host(case)
        self.done = self.drain = 0
        super().__init__(m, case, None, released)

    def mmio_map(self, page, length, read, rp, write, wp):
        if page != check_active.USB:
            return super().mmio_map(page, length, read, rp, write, wp)
        host = self.host

        def access(cpu, off, size, arg):
            value = read(cpu, off, size, arg)
            if off == 0x328:
                return value | self.done
            if off == 0x148 and value & (1 << 17):
                # The shared model starts bulk service after SET_CONTROL_LINE_STATE.
                # Use its 10 ms Timer5 step only while waiting for unsolicited IN.
                self.state['idle'] = not self.done and not host.pending and len(host.responses) in (0, len(REQUESTS))
                if len(host.heartbeats) >= 2 and not self.done and not host.stream:
                    self.drain += 1
                    if self.drain >= 4:
                        self.state['complete'] = True  # enable hosted RTOS deadline jump
                return (1 << 17) | int(bool(host.pending))
            if off == 0x1b0:
                return host.count()
            return value

        def store(cpu, off, size, value, arg):
            if off == 0x328:
                self.done &= ~value
            if off in (0x308, 0x310) and value & 1:
                # Complete through a separate W1C latch: the original Echo engine
                # must neither overwrite OUT data nor count IN as echoed bytes.
                assert self.reg_read(UC_ARM_REG_CPSR) & 255 == 0x13 and not self.done
                slot = self.shadow[off + 4]
                count = (value >> 8) & 0x1ffff
                assert slot % 32 == 0 and 0x415ee1c0 <= slot <= 0x415f1fe0 - 512
                assert count <= host.packet and bool(value & 2) == (off == 0x310)
                if off == 0x308:
                    assert count and count == host.count()
                    self.mem_write(slot, bytes(host.pending[:count]))
                    del host.pending[:count]
                    host.rx += count
                else:
                    host.receive(self.read_bytes(slot, count))
                self.done = 1 << ((off - 0x300) // 8)
                value &= ~1
            write(cpu, off, size, value, arg)

        super().mmio_map(page, length, access, rp, store, wp)

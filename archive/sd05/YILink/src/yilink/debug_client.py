"""Single-worker, synchronous client for cooperative DBG2 checkpoints."""

import math
import struct
import time
from dataclasses import dataclass

from serial import Serial

from .protocol import CRC, HEADER, RESPONSE, Decoder, encode

QUERY, RESUME, STEP, FINISH = range(0x30, 0x34)
RUNNING, PAUSED, DONE, FAULT, EXITING = range(1, 6)
_STATUS = struct.Struct('<4sIIIBiIIII')


class DebugError(RuntimeError):
    """A failed DBG2 operation; a lost reply never proves execution."""


@dataclass(frozen=True)
class DebugStatus:
    build: int
    session: int
    hit: int
    state: int
    result: int
    point: int
    line: int
    watch: int
    elapsed_ms: int  # Device time since USB session start, including pauses.

    @property
    def identity(self):
        return self.build, self.session, self.hit


def _decode(payload: bytes) -> DebugStatus:
    if not payload:
        raise DebugError('missing DBG2 status')
    if payload[0]:
        raise DebugError(f'DBG2 device status {payload[0]}')
    if len(payload) != 1 + _STATUS.size:
        raise DebugError('invalid DBG2 response length')
    magic, *fields = _STATUS.unpack_from(payload, 1)
    status = DebugStatus(*fields)
    if magic != b'DBG2' or status.state not in range(1, 6):
        raise DebugError('invalid DBG2 identity or state')
    return status


class DebugClient:
    """One outstanding request. Keep DTR asserted even while paused.

    On failure reconnect explicitly: only QUERY is sent, never the last action.
    elapsed_ms measures the most recent host exchange, not the device clock.
    """

    def __init__(self, port, baudrate=115200, timeout=1.0):
        if not math.isfinite(timeout) or timeout <= 0:
            raise ValueError('expected a positive finite timeout')
        self.port = port
        self.baudrate = baudrate
        self.timeout = timeout
        self.elapsed_ms = 0.0
        self._serial = None
        self._seq = 0
        self._status = None
        self._latest = None  # Preserve the hit high-water mark across reconnects.
        self._consumed = None
        self._finished = None

    @property
    def stream(self):
        """Borrow the serial port between synchronous transactions on this worker."""
        if not self.connected:
            raise DebugError('DBG2 not connected')
        return self._serial

    @property
    def connected(self) -> bool:
        return self._serial is not None and self._serial.is_open

    @property
    def can_finish(self) -> bool:
        s = self._status
        return (self.connected and s is not None and s.state in (PAUSED, DONE)
                and (s.state == DONE or s.identity != self._consumed)
                and (s.build, s.session) != self._finished)

    @property
    def can_act(self) -> bool:
        return self.can_finish and self._status.state == PAUSED

    def close(self):
        port, self._serial = self._serial, None
        self._status = None
        if port is not None:
            try:
                port.close()
            except OSError as exc:
                raise DebugError(str(exc)) from exc

    def connect(self) -> DebugStatus:
        if not self.connected:
            self.close()
            try:
                self._serial = Serial(self.port, self.baudrate, timeout=min(.02, self.timeout),
                                      write_timeout=self.timeout)
                self._serial.dtr = True
            except (OSError, ValueError) as exc:
                self.close()
                raise DebugError(str(exc)) from exc
        return self.query()

    def reconnect(self) -> DebugStatus:
        self.close()
        return self.connect()

    def query(self) -> DebugStatus:
        return self._exchange(QUERY)

    def resume(self) -> DebugStatus:
        return self._exchange(RESUME)

    def step(self) -> DebugStatus:
        return self._exchange(STEP)

    def finish(self) -> DebugStatus:
        return self._exchange(FINISH)

    def _exchange(self, kind) -> DebugStatus:
        if not self.connected:
            raise DebugError('DBG2 reconnect required')
        previous = self._status
        data = b''
        if kind != QUERY:
            if not (self.can_finish if kind == FINISH else self.can_act):
                raise DebugError('DBG2 action unavailable at this checkpoint')
            data = struct.pack('<III', *previous.identity)
        self._status = None
        self._seq = (self._seq + 1) & 0xffff
        request = encode(kind, self._seq, data)
        start = time.monotonic()
        try:
            if self._serial.write(request) != len(request):
                raise DebugError('short DBG2 write')
            status = self._receive(kind, start + self.timeout)
            if (self._latest is not None and self._latest[:2] == status.identity[:2]
                    and status.hit < self._latest[2]):
                raise DebugError('stale DBG2 hit')
            if kind != QUERY:
                if status.identity != previous.identity:
                    raise DebugError('DBG2 action identity mismatch')
                if kind == FINISH:
                    self._finished = status.build, status.session
                else:
                    self._consumed = previous.identity
            self._latest = status.identity
            self._status = status
            return status
        except (DebugError, OSError, ValueError) as exc:
            notify = getattr(self, 'before_close', None)
            if notify:
                notify(f'0x{kind:02x} seq={self._seq}: {exc}')
            self.close()
            raise DebugError(f'DBG2 0x{kind:02x}: {exc}') from exc
        finally:
            self.elapsed_ms = (time.monotonic() - start) * 1000

    def residency(self, kind=0x35):
        s = self._status
        if not self.connected or not s or s.build not in (0x04000001,0x05000001) or kind not in (0x34,0x35,0x36):
            raise DebugError('RAM4 unavailable')
        payload = b'' if kind == 0x35 else struct.pack('<II',s.build,s.session)
        self._seq = (self._seq+1)&65535
        request = encode(kind,self._seq,payload)
        if self.stream.write(request)!=len(request):
            raise DebugError('RAM4 short write')
        return self._receive(kind,time.monotonic()+self.timeout)

    def fixed_test(self, index):
        s=self._status
        if not self.can_act or s.build!=0x05000001 or index not in (0,1):
            raise DebugError('SD05 unavailable')
        self._seq=(self._seq+1)&65535
        frame=encode(0x37,self._seq,struct.pack('<IIB',s.build,s.session,index))
        if self.stream.write(frame)!=len(frame):
            raise DebugError('SD05 short write')
        return self._receive(0x37,time.monotonic()+self.timeout)

    def _receive(self, kind, deadline):
        decoder = Decoder()
        while time.monotonic() < deadline:
            if not self.connected:
                raise DebugError('DBG2 port closed')
            # Read just the header, then just the remaining body and CRC.
            need = HEADER.size - len(decoder.buf)
            if need <= 0:
                need += HEADER.unpack_from(decoder.buf)[-1] + CRC.size
            chunk = self._serial.read(need)
            if time.monotonic() >= deadline:
                break
            for response, seq, payload in decoder.feed(chunk):
                if (response, seq) != (kind | RESPONSE, self._seq):
                    raise DebugError('DBG2 response type or sequence mismatch')
                if kind==0x37:
                    if len(payload)!=13 or payload[0]:
                        raise DebugError('SD05 fixed self-test rejected')
                    return struct.unpack('<IIi',payload[1:])
                if kind in (0x34,0x35,0x36):
                    if len(payload)!=49 or payload[0]:
                        raise DebugError(f'RAM4 请求未通过：{payload[:1].hex()}')
                    values = struct.unpack('<4s11I',payload[1:])
                    if (values[:3] != (b'RAM4',self._status.build,self._status.session)
                            or values[3]>4 or values[-2:]!=(8192,256)):
                        raise DebugError('RAM4 状态不匹配')
                    return values[3:]
                return _decode(payload)
        raise DebugError('DBG2 timed out; reconnect required')

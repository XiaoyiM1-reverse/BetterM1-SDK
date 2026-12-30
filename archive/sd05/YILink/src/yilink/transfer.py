"""Synchronous YL02 image transfers. The caller owns the open serial port."""

import hashlib
import math
import struct
import time

from .protocol import CRC, HEADER, MAX_PAYLOAD, RESPONSE, Decoder, encode

RAM, SD = 0, 1
MAX_SIZE = 1 << 20
CHUNK_SIZE = MAX_PAYLOAD - 4
HELLO, BEGIN, CHUNK, FINISH, READ, CANCEL = range(0x20, 0x26)


class TransferError(OSError):
    """A valid negative response, or a failed read-back comparison."""


class Client:
    """One worker, one outstanding request. Never replay an uncertain write.

    timeout is per exchange. stopped() is polled between exchanges. A fresh
    HELLO also abandons any unfinished upload left on the device.
    """

    def __init__(self, stream, timeout=3.0, stopped=None):
        if not math.isfinite(timeout) or timeout <= 0:
            raise ValueError('expected a positive finite timeout')
        self.timeout = timeout
        self.stopped = stopped
        self._seq = 0
        self._attach(stream)

    def _attach(self, stream):
        self._ready = False
        self._broken = True
        # pyserial defaults to indefinite blocking for both operations.
        for attr in ('timeout', 'write_timeout'):
            if hasattr(stream, attr):
                limit = getattr(stream, attr)
                if limit is None or limit > self.timeout:
                    setattr(stream, attr, self.timeout)
        self.stream = stream
        self._broken = False

    def reconnect(self, stream) -> bytes:
        """Attach a freshly opened port; only the identity check is sent."""
        self._attach(stream)
        return self.hello()

    def _exchange(self, kind, data=b'') -> bytes:
        if self._broken:
            raise ConnectionError('YL02 reconnect required')
        if kind != CANCEL and self.stopped is not None and self.stopped():
            raise InterruptedError('YL02 stopped')
        self._seq = (self._seq + 1) & 0xffff
        request = encode(kind, self._seq, data)
        decoder = Decoder()
        deadline = time.monotonic() + self.timeout
        # Only a complete, matching response restores synchronization.
        self._broken = True
        if self.stream.write(request) != len(request):
            raise ConnectionError('short YL02 write')
        while time.monotonic() < deadline:
            if not getattr(self.stream, 'is_open', True):
                raise ConnectionError('YL02 port closed')
            # Avoid waiting for a full 140-byte frame on every small ACK.
            buf = decoder.buf
            need = HEADER.size - len(buf)
            if need <= 0:
                need += HEADER.unpack_from(buf)[-1] + CRC.size
            chunk = self.stream.read(need)
            if time.monotonic() >= deadline:
                break
            for response, seq, payload in decoder.feed(chunk):
                if (response, seq) != (kind | RESPONSE, self._seq) or not payload:
                    raise ValueError('invalid YL02 response type, sequence or status')
                status, body = payload[0], payload[1:]
                if status:
                    self._broken = False
                    raise TransferError(f'YL02 command 0x{kind:02x}: status {status}')
                if kind == HELLO:
                    if body != b'YL02':
                        raise ValueError('expected YL02 identity')
                elif len(body) > (CHUNK_SIZE if kind == READ else 0):
                    raise ValueError('unexpected YL02 response length')
                self._broken = False
                return body
        raise TimeoutError(f'YL02 command 0x{kind:02x} timed out; reconnect required')

    def hello(self) -> bytes:
        self._ready = False
        identity = self._exchange(HELLO)
        self._ready = True
        return identity

    def _prepare(self, dest):
        if type(dest) is not int or dest not in (RAM, SD):
            raise ValueError('expected RAM (0) or SD (1)')
        if not self._ready:
            self.hello()

    def upload(self, data: bytes, dest: int, progress=None) -> None:
        """Report acknowledged byte counts; success requires exact read-back."""
        if not isinstance(data, bytes) or not 1 <= len(data) <= MAX_SIZE:
            raise ValueError(f'expected 1..{MAX_SIZE} image bytes')
        self._prepare(dest)
        self._exchange(BEGIN, struct.pack('<BI32s', dest, len(data), hashlib.sha256(data).digest()))
        try:
            for pos in range(0, len(data), CHUNK_SIZE):
                block = data[pos:pos + CHUNK_SIZE]
                self._exchange(CHUNK, struct.pack('<I', pos) + block)
                if progress is not None:
                    progress(pos + len(block), len(data))
            self._exchange(FINISH)
        except Exception:
            if not self._broken:
                try:
                    self._exchange(CANCEL)
                except (OSError, ValueError):
                    self._ready = False
            raise
        if self.download(dest) != data:
            raise TransferError('YL02 read-back mismatch after FINISH')

    def download(self, dest: int, progress=None) -> bytes:
        """Read to short block, reporting (bytes received, 0) until EOF."""
        self._prepare(dest)
        data = bytearray()
        while True:
            block = self._exchange(READ, struct.pack('<BI', dest, len(data)))
            if len(data) + len(block) > MAX_SIZE:
                raise ValueError('oversized YL02 image')
            data.extend(block)
            eof = len(block) < CHUNK_SIZE
            if progress is not None:
                progress(len(data), len(data) if eof else 0)
            if eof:
                return bytes(data)

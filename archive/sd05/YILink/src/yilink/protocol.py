"""YL v1 framing and RC1 validation adapted from YILoader/tools/yilink."""

import re
import struct
import zlib

HEADER = struct.Struct('<2sBBHH')
CRC = struct.Struct('<I')
HELLO = 1
LOG = 5
RESPONSE = 0x80
MAX_PAYLOAD = 128
RECORDS = 1000


def encode(kind, seq, payload=b''):
    if len(payload) > MAX_PAYLOAD:
        raise ValueError('oversize payload')
    body = HEADER.pack(b'YL', 1, kind, seq, len(payload)) + payload
    return body + CRC.pack(zlib.crc32(body))


class Decoder:
    """Allow leading partial data at DTR; fail on corrupt framed evidence."""

    def __init__(self):
        self.buf = bytearray()

    def feed(self, data):
        buf = self.buf
        buf.extend(data)
        while len(buf) >= HEADER.size:
            start = buf.find(b'YL')
            if start == -1:
                del buf[:-1]
                return
            del buf[:start]
            if len(buf) < HEADER.size:
                return
            _, version, kind, seq, size = HEADER.unpack_from(buf)
            if version != 1 or size > MAX_PAYLOAD:
                raise ValueError('invalid YL header')
            end = HEADER.size + size
            if len(buf) < end + CRC.size:
                return
            if zlib.crc32(buf[:end]) != CRC.unpack_from(buf, end)[0]:
                raise ValueError('invalid YL CRC')
            payload = bytes(buf[HEADER.size:end])
            del buf[:end + CRC.size]
            yield kind, seq, payload


class LoggerSession:
    """Check both frame sequence and EasyLogger text in a single session."""

    def __init__(self):
        self.decoder = Decoder()
        self.expected = 0
        self.session = None

    @property
    def complete(self):
        return self.expected == RECORDS + 2

    def feed(self, data):
        for kind, seq, payload in self.decoder.feed(data):
            if self.expected == 0:
                if (kind, seq, payload) != (HELLO | RESPONSE, 1, b'LOGGER'):
                    raise ValueError('expected LOGGER identity')
                self.expected = 1
                yield dict(event='hello', identity='LOGGER')
                continue
            match = re.fullmatch(rb'I/LOGGER +session=(\d+) (.*)\n', payload)
            tail = (f'seq={self.expected}' if self.expected <= RECORDS
                    else f'done={RECORDS} dropped=0')
            if (self.complete or kind != LOG or seq != self.expected
                    or not match or match[2] != tail.encode()):
                raise ValueError(f'invalid record at {self.expected}')
            if self.session is None:
                self.session = match[1]
            if self.session != match[1]:
                raise ValueError('session changed')
            self.expected += 1
            yield dict(event='log', seq=seq, text=payload.decode().rstrip())
            if self.complete:
                return  # RC1 ends at its trailer regardless of serial chunking.

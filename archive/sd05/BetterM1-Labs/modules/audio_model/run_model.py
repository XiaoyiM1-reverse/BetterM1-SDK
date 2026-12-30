"""Offline prompt playback checks. All payloads are synthetic silence."""

import struct
import unittest
from typing import NamedTuple


# ID by row: channels, data bytes, frames, rounded ms, programmed span B, remainder B
CASES = (
    (1, 16558, 8279, 172, 16544, 14),
    (2, 286632, 71658, 1493, 286624, 8),
    (1, 53150, 26575, 554, 53120, 30),
    (1, 205294, 102647, 2138, 205280, 14),
    (2, 68496, 17124, 357, 68480, 16),
)
FMT = struct.Struct('<HHIIHH')
DRAM_VIEW = 0x40000000
STEP_WORDS = 0xFA0


def chunk(tag, payload):
    return tag + struct.pack('<I', len(payload)) + payload + bytes(len(payload) % 2)


def fixture(channels, size, junk=b'', fmt=None):
    frame = channels * 2
    if fmt is None:
        fmt = FMT.pack(1, channels, 48000, 48000 * frame, frame, 16)
    prefix = chunk(b'JUNK', junk) if junk else b''
    return chunk(b'RIFF', b'WAVE' + prefix + chunk(b'fmt ', fmt) + chunk(b'data', bytes(size)))


class Pcm(NamedTuple):
    offset: int
    size: int
    channels: int
    frames: int
    ms: float


def parse(blob):
    """Strict fixture profile, not a general WAVE decoder."""
    if (len(blob) < 12 or blob[:4] != b'RIFF' or blob[8:12] != b'WAVE'
            or struct.unpack_from('<I', blob, 4)[0] != len(blob) - 8):
        raise ValueError('invalid RIFF/WAVE envelope')
    pos = 12
    fields = {}
    while pos < len(blob):
        if len(blob) - pos < 8:
            raise ValueError('short chunk header')
        tag, size = struct.unpack_from('<4sI', blob, pos)
        pos += 8
        end = pos + size + size % 2
        if end > len(blob):
            raise ValueError('short chunk or missing pad')
        if tag in (b'fmt ', b'data'):
            if tag in fields:
                raise ValueError('duplicate chunk')
            fields[tag] = pos, size
        pos = end
    if len(fields) != 2 or fields[b'fmt '][1] != FMT.size:
        raise ValueError('expected PCM fmt and data')
    tag, channels, rate, bps, frame, bits = FMT.unpack_from(blob, fields[b'fmt '][0])
    if (tag != 1 or channels not in (1, 2) or rate != 48000 or bits != 16
            or frame != channels * 2 or bps != rate * frame):
        raise ValueError('unexpected PCM format')
    offset, size = fields[b'data']
    if not size or size % frame:
        raise ValueError('expected whole nonempty PCM frames')
    return Pcm(offset, size, channels, size // frame, size * 1000 / bps)


def dma_words(data_address, size):
    """In-place arithmetic only; caller supplies a synthetic DRAM-view address."""
    if not DRAM_VIEW < data_address <= 0xFFFFFFFF or data_address % 4:
        raise ValueError('expected nonzero word offset')
    if size < 32 or data_address + size > 1 << 32:
        raise ValueError('empty programmed span or address overflow')
    start = (data_address - DRAM_VIEW) >> 2
    end = (data_address + size - DRAM_VIEW) >> 2
    return start, start + ((end - start) & ~7), STEP_WORDS


def task_trace(prompt_id, observations):
    """Single accepted request, optional repeat, non-null callback; no DAC inference."""
    if not 0 <= prompt_id < len(CASES):
        raise ValueError('invalid prompt ID')
    state = 'queued'
    for event in observations:
        if state == 'queued' and event == 'dequeue':
            state = 'playing'
        elif state == 'playing' and event in ('irq24', 'halt20', 'dma_idle', 'timeout'):
            continue  # observations alone do not establish task completion
        elif state == 'playing' and isinstance(event, int):
            if event & 0xA:
                state = 'stopping'
        elif state == 'playing' and event in ('cancel', 'last_iteration'):
            state = 'stopping'
        elif state == 'stopping' and event == 'cleanup':
            state = 'closed'
        elif state == 'closed' and event == 'callback':
            state = 'notified'
        else:
            raise ValueError(f'{event!r} unexpected in {state}')
    return state


class Checks(unittest.TestCase):
    def test_catalog(self):
        for index, case in enumerate(CASES):
            channels, size, frames, ms, span, tail = case
            for junk, offset in ((b'', 44), (b'abc', 56)):
                with self.subTest(index=index, junk=junk):
                    pcm = parse(fixture(channels, size, junk))
                    self.assertEqual(pcm[:4], (offset, size, channels, frames))
                    self.assertEqual(round(pcm.ms), ms)
                    start, end, step = dma_words(DRAM_VIEW + pcm.offset, pcm.size)
                    self.assertEqual((start * 4, step * 4), (offset, 16000))
                    self.assertEqual((end - start) * 4, span)
                    self.assertEqual(pcm.size - span, tail)

    def test_container_errors(self):
        wav = fixture(1, 32)
        for blob in (wav[:-1], b'RIFX' + wav[4:], wav[:8] + b'xxxx' + wav[12:],
                     wav[:40] + struct.pack('<I', 33) + wav[44:],
                     chunk(b'RIFF', wav[8:] + chunk(b'data', b'')),
                     chunk(b'RIFF', wav[8:36]), chunk(b'RIFF', wav[8:] + b'xx'),
                     fixture(1, 32, fmt=b''), fixture(1, 0), fixture(1, 33), fixture(2, 34)):
            with self.assertRaises(ValueError):
                parse(blob)

    def test_invalid_format_fields(self):
        for i, invalid in enumerate((3, 3, 44100, 48000, 4, 8)):
            fields = [1, 1, 48000, 96000, 2, 16]
            fields[i] = invalid
            with self.assertRaises(ValueError):
                parse(fixture(1, 32, fmt=FMT.pack(*fields)))

    def test_dma_boundaries(self):
        for size in (32, 34, 62, 64, 66):
            self.assertEqual(dma_words(DRAM_VIEW + 4, size), (1, 1 + size // 32 * 8, 4000))
        unaligned = parse(fixture(1, 32, b'x'))
        for address, size in ((DRAM_VIEW + unaligned.offset, 32), (DRAM_VIEW, 32),
                              (DRAM_VIEW + 4, 30), (0xFFFFFFFC, 32)):
            with self.assertRaises(ValueError):
                dma_words(address, size)

    def test_completion(self):
        self.assertEqual(task_trace(0, []), 'queued')
        prefix = ['dequeue', 'irq24', 'halt20', 'dma_idle', 'timeout', 0x5]
        self.assertEqual(task_trace(4, prefix), 'playing')
        for reason in (2, 8, 10, 'cancel', 'last_iteration'):
            stop = prefix + [reason]
            self.assertEqual(task_trace(2, stop), 'stopping')
            self.assertEqual(task_trace(2, stop + ['cleanup']), 'closed')
            self.assertEqual(task_trace(2, stop + ['cleanup', 'callback']), 'notified')

    def test_invalid_order(self):
        for pid, events in ((-1, []), (5, []), (0, ['callback']), (1, ['dequeue', 'callback']),
                            (3, ['dequeue', 2, 'callback']),
                            (4, ['dequeue', 8, 'cleanup', 'callback', 'callback'])):
            with self.assertRaises(ValueError):
                task_trace(pid, events)


if __name__ == '__main__':
    unittest.main(verbosity=2)

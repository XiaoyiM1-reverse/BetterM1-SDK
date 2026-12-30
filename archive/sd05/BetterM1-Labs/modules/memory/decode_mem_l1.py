"""Decode a saved YLMEML1.BIN without relying on the ARM code's verdict."""
import argparse
import json
from pathlib import Path
import struct
import zlib

BASE = 0x415de000
PAGE = 4096
SIZE = PAGE * 16
MASK = 0xffffffff


def reference(phase):
    seed = 0x4d314c31
    for off in range(0, SIZE, 4):
        seed = (seed * 1664525 + 1013904223) & MASK
        yield ((BASE + off) ^ 0x5aa55aa5, 0x55aa55aa, 0xaa55aa55, seed)[min(phase, 3)]


def decode(raw):
    if len(raw) != 384:
        raise ValueError('report length')
    w = struct.unpack('<96I', raw)
    if sum(w) & MASK or w[:5] != (0x314c4d59, 1, BASE, SIZE, PAGE):
        raise ValueError('report checksum or format')
    flags, phase, offset = w[5:8]
    if phase > 5 or flags & ~31 or w[12] or w[22] != 81952 or any(w[57:95]):
        raise ValueError('unknown fields or layout')
    pages = w[13] - phase * 16
    if not 0 <= pages <= 16 or w[18] not in (phase, phase+1):
        raise ValueError('progress')
    expected = list(reference(phase))
    data = struct.pack('<16384I', *expected)
    crc = tuple(zlib.crc32(data[i*PAGE:(i+1)*PAGE]) for i in range(pages))
    actual = w[24:24+pages]
    bad = sum(1 << i for i in range(pages) if crc[i] != actual[i])
    checks = {
        'complete': phase == 5 and w[18] == 6 and w[13] == 96,
        'stack': 0 < w[11] < 8192 and not w[9] % 32 and not w[56] % 8
                 and 0x415da020 + 1024 + 32 <= w[9]-8192 <= w[56] < w[9] <= BASE-64,
        'context': w[8] == w[10] != 0 and w[20] & 63 == 19 and not (w[20] ^ w[21]) & 255,
        'crc': not bad and not w[19] and w[40:40+pages] == crc,
        'edges': (w[14], w[15]) == (expected[0], expected[-1]),
        'clean': not flags and offset == MASK and not (w[16] | w[17] | w[23]),
    }
    if flags & 1 and (offset >= SIZE or offset % 4 or w[23] != BASE + offset
                      or expected[offset//4] != w[16] or w[16] == w[17]):
        raise ValueError('first mismatch')
    return dict(passed=all(checks.values()), checks=checks, flags=flags, pass_index=phase,
                completed=w[18], page_checks=w[13], stack_used=w[11], stack_top=w[9],
                private_sp=w[56], host_sp=w[8], restored_sp=w[10], cache='unknown',
                first_address=w[23] or None, offset=None if offset == MASK else offset,
                expected=w[16], observed=w[17], crc_mask=w[19], verified_crc_mask=bad,
                actual_crc=actual, expected_crc=w[40:40+pages], image_bytes=w[22])


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('report', type=Path)
    args = parser.parse_args()
    try:
        result = decode(args.report.read_bytes())
    except (ValueError, OSError) as exc:
        parser.error(str(exc))
    print(json.dumps(result, indent=2))
    raise SystemExit(0 if result['passed'] else 1)

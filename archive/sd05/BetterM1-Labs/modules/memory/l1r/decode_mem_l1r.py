"""Decode YLMEMLR.BIN; a passing report only describes simulated time."""
import argparse
import json
from pathlib import Path
import struct
import zlib

BASE, PAGE, SIZE, MASK = 0x415e4000, 4096, 65536, 0xffffffff
TOP, STEP = 0x415de420, 10000


def reference():
    seed = 0x4d314c31
    for _ in range(SIZE // 4):
        seed = (seed * 1664525 + 1013904223) & MASK
        yield seed


def decode(raw):
    if len(raw) != 384:
        raise ValueError('report length')
    w = struct.unpack('<96I', raw)
    if sum(w) & MASK or w[:5] != (0x524c4d59, 1, BASE, SIZE, PAGE):
        raise ValueError('report checksum or format')
    flags, phase, offset = w[5:8]
    target, step, request, response = w[57:61]
    if (target not in (60000, 300000) or step != STEP or flags & ~255 or w[12]
            or w[22] != 106528 or w[92] != 0x53494d31 or w[94]):
        raise ValueError('unknown fields or layout')
    last = target // STEP
    pages = w[13] - phase * 16
    if (not phase <= request <= last or request > phase + 1 or not 0 <= pages <= 16
            or w[18] not in (phase, phase+1)):
        raise ValueError('progress')
    expected = list(reference())
    data = struct.pack('<16384I', *expected)
    crc = tuple(zlib.crc32(data[i*PAGE:(i+1)*PAGE]) for i in range(pages))
    actual = w[24:24+pages]
    bad = sum(1 << i for i in range(pages) if crc[i] != actual[i])
    times = w[61:62+phase] if pages else ()
    checks = {
        'complete': phase == last and w[18] == last+1 and pages == 16 and w[93] == SIZE//4,
        'timing': request == last and response == target and not any(w[62+phase:92])
                  and times == tuple(range(0, target+1, STEP)),
        'stack': 0 < w[11] < 8192 and w[9] == TOP and not w[56] % 8
                 and TOP-w[11] <= w[56] < TOP,
        'context': w[8] == w[10] != 0 and w[20] & 63 == 19 and not (w[20] ^ w[21]) & 255,
        'crc': not bad and not w[19] and w[40:40+pages] == crc,
        'edges': (w[14], w[15]) == (expected[0], expected[-1]),
        'clean': not flags and offset == MASK and not (w[16] | w[17] | w[23]),
    }
    if flags & 1 and (offset >= pages*PAGE or offset % 4 or w[23] != BASE + offset
                      or expected[offset//4] != w[16] or w[16] == w[17]):
        raise ValueError('first mismatch')
    return dict(passed=all(checks.values()), checks=checks, flags=flags, pass_index=phase,
                completed=w[18], page_checks=w[13], stack_used=w[11], stack_top=w[9],
                private_sp=w[56], host_sp=w[8], restored_sp=w[10], cache='unknown',
                first_address=w[23] or None, offset=None if offset == MASK else offset,
                expected=w[16], observed=w[17], crc_mask=w[19], verified_crc_mask=bad,
                actual_crc=actual, expected_crc=w[40:40+pages], image_bytes=w[22],
                simulated=True, target_ms=target, step_ms=step, request=request,
                response_ms=response, timestamps_ms=times, fill_words=w[93])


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

"""Build the offline candidate with the B611 loader ABI, not its SD logic."""
import hashlib
import os
from pathlib import Path
import struct
import sys

src = Path(__file__).resolve().parent
out = src.parents[1] / 'out/usb-ram-probe'
sys.dont_write_bytecode = True
sys.path.insert(0, str(src.parents[2] / 'workbench/firmware/yiloader'))
import build_lab as lab


def build(tone=False):
    global out
    out = src.parents[1] / 'out/usb-ram-probe'
    if tone:
        out = out/'recovery-tone'
    b = lab.b
    out.mkdir(parents=True, exist_ok=True)
    lab.out = out
    for name in ('TEMP', 'TMP', 'TMPDIR'):
        os.environ[name] = str(out)
    body, s = lab.build('probe', [b.ROOT/'src/boot02_entry.S', src/'probe.c'],
                        ['-T', str(b.LINKER_SCRIPT), '-fstack-usage'] + (['-DRECOVERY_TONE'] if tone else []))
    size = len(body) + 32
    if not (s['_start'] == b.ENTRY <= s['yl_entry'] < s['slot']
            and b.ENTRY <= s['observe'] < s['slot'] and s['slot'] % 32 == 0
            and s['slot'] + 56320 == s['__image_end'] == b.BASE + size <= b.SAFE_BODY_END + 1
            and size <= min(77488, b.PLUSMAX) and body[-56320:] == bytes(56320)):
        raise ValueError('invalid layout')
    h = [b.MAGIC, 1, size, b.CACHED_BASE, b.CACHED_ENTRY, 0, b.FOR_F2, 0]
    h[5] = (-sum(h) - sum(struct.unpack(f'<{len(body)//4}I', body))) & 0xffffffff
    image = struct.pack('<8I', *h) + body
    (out/'M1PLUS.BIN').write_bytes(image)
    line = hashlib.sha256(image).hexdigest() + '  M1PLUS.BIN'
    (out/'SHA256SUMS').write_text(line + '\n', encoding='ascii')
    print(size, hex(s['slot'] + 0x40000000), line)
    return s


if __name__ == '__main__':
    build()

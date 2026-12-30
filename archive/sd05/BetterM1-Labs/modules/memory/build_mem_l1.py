"""Standalone L1 experiment. Does not relax other Labs' size gates."""
import hashlib
import os
from pathlib import Path
import struct
import subprocess

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
SDK = ROOT.parent / 'BetterM1-SDK'
OUT = ROOT / 'out/mem-l1'
BASE = 0x015DA000


def symbols(elf):
    text = subprocess.check_output(['arm-none-eabi-nm', '-n', elf], text=True)
    return {name: int(addr, 16) for addr, _, name in map(str.split, text.splitlines())}


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    elf, raw = OUT / 'mem_l1.elf', OUT / 'mem_l1.body.bin'
    env = dict(os.environ, TEMP=str(OUT), TMP=str(OUT), TMPDIR=str(OUT))
    subprocess.run([
        'arm-none-eabi-gcc', '-mcpu=arm926ej-s', '-marm', '-mfloat-abi=soft',
        '-mno-unaligned-access', '-Os', '-Wall', '-Wextra', '-Werror', '-std=c11',
        '-ffreestanding', '-fno-builtin', '-fno-stack-protector', '-nostdlib',
        '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
        '-Wl,--build-id=none', '-Wl,--no-warn-rwx-segments',
        '-I', SDK / 'bsp/memory/include', '-I', SDK / 'bsp/sd/include',
        '-T', HERE / 'mem_l1.ld', '-Wl,-Map=' + str(OUT / 'mem_l1.map'),
        ROOT / 'src/boot02_entry.S', HERE / 'mem_l1_entry.S', HERE / 'mem_l1.c',
        SDK / 'bsp/memory/src/m1_memory.c', '-o', elf,
    ], env=env, check=True)
    subprocess.run(['arm-none-eabi-objcopy', '-O', 'binary', elf, raw], check=True)
    s = symbols(elf)
    body = raw.read_bytes()
    total = len(body) + 32
    if not (s['_start'] == BASE + 32 and all(s['_start'] < s[name] < s['__code_end']
            for name in ('mem_l1_run', 'mem_l1_enter', 'yl_entry', 'm1_mem_owned'))
            and s['__image_end'] == BASE + total <= 0x015FF000
            and 77488 < total <= 0xFD000 and not total % 4
            and not any(body[s['__state_start'] - BASE - 32:])):
        raise ValueError('invalid L1 file-backed layout')
    h = [0x4c50314d, 1, total, 0xc15da000, 0xc15da020, 0, 0x32662d32, 0]
    h[5] = (-sum(h) - sum(struct.unpack(f'<{len(body)//4}I', body))) & 0xffffffff
    image = struct.pack('<8I', *h) + body
    (OUT / 'M1PLUS.BIN').write_bytes(image)
    digest = hashlib.sha256(image).hexdigest()
    (OUT / 'mem_l1.sha256').write_text(digest + '  M1PLUS.BIN\n', encoding='ascii')
    print('M1PLUS.BIN', total, hex(s['__isolated_start']), hex(s['__isolated_end']), digest)


if __name__ == '__main__':
    main()

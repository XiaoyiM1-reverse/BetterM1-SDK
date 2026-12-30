"""Build both simulation-only L1R time profiles."""
import hashlib
import os
from pathlib import Path
import struct
import subprocess
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
from build_mem_l1 import BASE, ROOT, SDK, symbols

OUT = ROOT / 'out/mem-l1r'


def build(seconds):
    dst = OUT / str(seconds)
    dst.mkdir(parents=True, exist_ok=True)
    elf, raw = dst / 'mem_l1r.elf', dst / 'mem_l1r.body.bin'
    env = dict(os.environ, TEMP=str(dst), TMP=str(dst), TMPDIR=str(dst))
    subprocess.run([
        'arm-none-eabi-gcc', '-mcpu=arm926ej-s', '-marm', '-mfloat-abi=soft',
        '-mno-unaligned-access', '-Os', '-Wall', '-Wextra', '-Werror', '-std=c11',
        '-ffreestanding', '-fno-builtin', '-fno-stack-protector', '-nostdlib',
        '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
        '-Wl,--build-id=none', '-Wl,--no-warn-rwx-segments', f'-DSECONDS={seconds}',
        '-I', SDK / 'bsp/memory/include', '-I', SDK / 'bsp/sd/include',
        '-T', HERE / 'mem_l1r.ld', '-Wl,-Map=' + str(dst / 'mem_l1r.map'),
        ROOT / 'src/boot02_entry.S', HERE.parent / 'mem_l1_entry.S', HERE / 'sim_clock.S',
        HERE / 'mem_l1r.c', SDK / 'bsp/memory/src/m1_memory.c', '-o', elf,
    ], env=env, check=True)
    subprocess.run(['arm-none-eabi-objcopy', '-O', 'binary', elf, raw], check=True)
    s = symbols(elf)
    body = raw.read_bytes()
    total = len(body) + 32
    if not (s['_start'] == BASE + 32 and all(s['_start'] < s[name] < s['__code_end']
            for name in ('mem_l1_run', 'mem_l1_enter', 'yl_entry', 'mem_l1r_yield', 'm1_mem_owned'))
            and s['__image_end'] == BASE + total == 0x015f4020
            and s['__state_start'] == 0x015dc000 and s['__stack_end'] == 0x015de420
            and not any(body[s['__state_start'] - BASE - 32:])):
        raise ValueError('invalid L1R file-backed layout')
    h = [0x4c50314d, 1, total, 0xc15da000, 0xc15da020, 0, 0x32662d32, 0]
    h[5] = (-sum(h) - sum(struct.unpack(f'<{len(body)//4}I', body))) & 0xffffffff
    image = struct.pack('<8I', *h) + body
    (dst / 'M1PLUS.BIN').write_bytes(image)
    digest = hashlib.sha256(image).hexdigest()
    (dst / 'mem_l1r.sha256').write_text(digest + '  M1PLUS.BIN\n', encoding='ascii')
    print('SIM ONLY', seconds, total, 'code', s['__code_end'] - s['_start'], digest)


if __name__ == '__main__':
    for profile in (60, 300):
        build(profile)

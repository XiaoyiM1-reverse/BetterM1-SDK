"""Build two independent returnable ARM ELF fixtures, without device I/O."""
import argparse
import os
from pathlib import Path
import subprocess

HERE = Path(__file__).resolve().parent
SDK = Path(os.environ.get('YILOADER_SDK', HERE.parents[2] / 'BetterM1-SDK'))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sdk', type=Path, default=SDK)
    parser.add_argument('--cc', default='arm-none-eabi-gcc')
    parser.add_argument('--out', type=Path, default=HERE / 'build')
    parser.add_argument('--app', choices=('hello', 'timer', 'all'), default='all')
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    startup = args.sdk / 'startup'
    bsp = args.sdk / 'bsp'
    for name in ('hello', 'timer'):
        if args.app not in ('all', name):
            continue
        sources = [startup / 'startup.S', HERE / f'{name}.c']
        if name == 'timer':
            sources.append(bsp / 'timer/m1_timer.c')
        elf = args.out / f'{name}.elf'
        subprocess.run([
            args.cc, '-mcpu=arm926ej-s', '-marm', '-mfloat-abi=soft', '-Os',
            '-Wall', '-Wextra', '-Werror', '-ffreestanding', '-fno-builtin',
            '-fno-unwind-tables', '-fno-asynchronous-unwind-tables',
            '-ffunction-sections', '-fdata-sections', '-nostdlib',
            '-Wl,-z,max-page-size=4,-z,noexecstack,--build-id=none,--gc-sections,--fatal-warnings',
            '-I', bsp / 'include', '-T', startup / 'returnable.ld',
            *sources, '-o', elf,
        ], check=True)
        print(f'{elf}: {elf.stat().st_size} bytes')


if __name__ == '__main__':
    main()

"""Execute this candidate's TEST.ELF through the ARM926 hosted loader model."""
import argparse
from pathlib import Path
import struct
import sys
import tempfile
import zlib

from unicorn import UC_ARCH_ARM, UC_MODE_ARM, UC_PROT_READ, UC_PROT_WRITE, Uc
from unicorn.arm_const import UC_CPU_ARM_926

HERE = Path(__file__).resolve().parent
LABS = HERE.parents[1]
sys.path.insert(0, str(LABS / 'modules' / 'hosted_elf'))
from run_model import (Card, INPUT, IO, LOADER_BASE, LOADER_SIZE, OUTPUT, RW, RX,
                       SD_READ, SD_WRITE, SLOT, SLOT_SIZE, STACK, STOP, elf_loads, run)


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--loader', type=Path, required=True)
    p.add_argument('--test', type=Path, required=True)
    args = p.parse_args()
    sys.path.insert(0, str(LABS.parent / 'BetterM1-SDK' / 'tests' / 'storage'))
    import make_fat32 as fixture

    loader = args.loader.read_bytes()
    start, loader_segments = elf_loads(loader)
    symbols = (Path(args.loader).with_suffix('.nm').read_text(encoding='utf8')
               if Path(args.loader).with_suffix('.nm').is_file() else '')
    if not symbols:
        import subprocess
        symbols = subprocess.check_output(['arm-none-eabi-nm', '--defined-only',
                                           str(args.loader)], text=True)
    invoke, = [int(line.split()[0], 16) for line in symbols.splitlines()
               if line.endswith(' T yl_hosted_model_invoke')]
    cpu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    cpu.ctl_set_cpu_model(UC_CPU_ARM_926)
    cpu.mem_map(LOADER_BASE, LOADER_SIZE, RW)
    cpu.mem_map(0x110000, 0x1000, RX)
    cpu.mem_map(0x111000, 0xf000, RW)
    cpu.mem_map(SLOT, SLOT_SIZE, RW)
    for addr, flags, data, size in loader_segments:
        assert LOADER_BASE <= addr and addr + size <= LOADER_BASE + LOADER_SIZE
        assert addr % 0x1000 == 0 and flags in (5, 6)
        cpu.mem_write(addr, data.ljust(size, b'\0'))
        cpu.mem_protect(addr, (size + 0xfff) & ~0xfff, RX if flags == 5 else RW)

    test = args.test.read_bytes()
    module = elf_loads(test)
    crc = zlib.crc32(test)
    with tempfile.TemporaryDirectory(prefix='elf-exec-card-', dir=args.test.parent) as temp:
        path = Path(temp) / 'fixture'
        fixture.create_image(path, test)
        with path.open('rb') as image:
            for name, ticks, expected_rc in (('normal', 7, 42), ('mbr', 7, 42),
                                              ('negative', 0, -12), ('reload', 7, 42)):
                card = Card(fixture, image, name)
                run(cpu, start, invoke, module, card, len(test), crc, ticks,
                    expected_status=0, expected_fat=0, expected_yl=0,
                    expected_rc=expected_rc)
                print('loaded', name, 'entry', hex(module[0]), 'rc', expected_rc)


if __name__ == '__main__':
    main()

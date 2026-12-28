"""Execute the host contract tests as a freestanding ARM926 image."""

from pathlib import Path
import subprocess
import sys

from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_PROT_EXEC, UC_PROT_READ, UC_PROT_WRITE
from unicorn.arm_const import UC_CPU_ARM_926, UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_SP


def run(out):
    root = Path(__file__).resolve().parents[1]
    out.mkdir(parents=True, exist_ok=True)
    elf = out / 'memory.elf'
    image = out / 'memory.bin'
    code, stack, stop = 0x100000, 0x200000, 0x300000
    subprocess.run([
        'arm-none-eabi-gcc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-Os',
        '-mcpu=arm926ej-s', '-marm', '-mfloat-abi=soft', '-mno-unaligned-access',
        '-ffreestanding', '-nostdlib', '-I', root / 'include',
        root / 'src/m1_memory.c', root / 'tests/test_memory.c',
        f'-Wl,-Ttext={code:#x},-e,main', '-o', elf,
    ], check=True)
    subprocess.run(['arm-none-eabi-objcopy', '-O', 'binary', '-j', '.text',
                    '-j', '.rodata', elf, image], check=True)
    with (out / 'symbols.txt').open('w+') as listing:
        subprocess.run(['arm-none-eabi-nm', elf], stdout=listing, check=True)
        listing.seek(0)
        symbols = listing.read()
    entry = next(int(s.split()[0], 16) for s in symbols.splitlines() if s.endswith(' T main'))
    cpu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    cpu.ctl_set_cpu_model(UC_CPU_ARM_926)
    cpu.mem_map(code, 0x10000, UC_PROT_READ | UC_PROT_EXEC)
    cpu.mem_write(code, image.read_bytes())
    cpu.mem_map(stack, 4096, UC_PROT_READ | UC_PROT_WRITE)
    cpu.reg_write(UC_ARM_REG_SP, stack + 4096)
    cpu.reg_write(UC_ARM_REG_LR, stop)
    cpu.emu_start(entry, stop, count=100000)
    if cpu.reg_read(UC_ARM_REG_PC) != stop:
        raise SystemExit('ARM instruction budget exceeded')
    line = cpu.reg_read(UC_ARM_REG_R0)
    if line:
        raise SystemExit(f'test_memory.c:{line}: check failed')
    print('ARM926 memory contract passed')


if __name__ == '__main__':
    run(Path(sys.argv[1]))

"""Execute the C golden-vector test on an emulated ARM926, without hardware."""
from pathlib import Path
import subprocess
import tempfile

from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM
from unicorn.arm_const import UC_CPU_ARM_926, UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_SP, UC_ARM_REG_R0

root = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as tmp:
    elf = Path(tmp) / 'test.elf'
    binary = elf.with_suffix('.bin')
    subprocess.run(['arm-none-eabi-gcc', '-mcpu=arm926ej-s', '-marm', '-std=c11', '-Os',
                    '-Wall', '-Wextra', '-Werror', '-ffreestanding', '-nostdlib',
                    '-I', root/'include', root/'src/crash.c', root/'tests/test_crash.c',
                    '-Wl,-Ttext=0x10000,-e,main', '-o', elf], check=True)
    subprocess.run(['arm-none-eabi-objcopy', '-O', 'binary', elf, binary], check=True)
    subprocess.run(['arm-none-eabi-size', elf], check=True)
    entry = int.from_bytes(elf.read_bytes()[24:28], 'little')
    cpu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    cpu.ctl_set_cpu_model(UC_CPU_ARM_926)
    cpu.mem_map(0x10000, 0x4000)
    cpu.mem_write(0x10000, binary.read_bytes())
    cpu.reg_write(UC_ARM_REG_SP, 0x14000)
    cpu.reg_write(UC_ARM_REG_LR, 0x13000)
    cpu.emu_start(entry, 0x13000, count=50000)
    if cpu.reg_read(UC_ARM_REG_PC) != 0x13000:
        raise RuntimeError('instruction budget exceeded')
    if line := cpu.reg_read(UC_ARM_REG_R0):
        raise RuntimeError(f'test_crash.c:{line}')
    print('ARM926 simulated Data Abort frame: PASS')

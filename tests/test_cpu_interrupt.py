"""Run with Python + Unicorn 2 and arm-none-eabi tools on PATH (or ARM_GCC)."""

from itertools import product
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM
from unicorn.arm_const import (UC_CPU_ARM_926, UC_ARM_REG_CPSR, UC_ARM_REG_LR,
                               UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_SP)

SOURCE = Path(__file__).resolve().with_suffix('.c')
BASE, STOP = 0x10000, 0x11000
MASKS = (0, 0x40, 0x80, 0xc0)


def build(directory, optimization):
    gcc = shutil.which(os.environ.get('ARM_GCC', 'arm-none-eabi-gcc'))
    if not gcc:
        raise FileNotFoundError('Set ARM_GCC to arm-none-eabi-gcc')
    tools = Path(gcc).parent
    elf = directory / 'test.elf'
    binary = directory / 'test.bin'
    subprocess.run([gcc, '-mcpu=arm926ej-s', '-marm', '-std=c11', optimization,
                    '-Wall', '-Wextra', '-Werror', '-ffreestanding', '-nostdlib',
                    '-I', SOURCE.parents[1] / 'core/include', SOURCE,
                    f'-Wl,-Ttext={BASE:#x},-e,save_mask', '-o', elf], check=True)
    subprocess.run([tools / 'arm-none-eabi-objcopy', '-j', '.text', '-O',
                    'binary', elf, binary], check=True)
    symbols = subprocess.check_output([tools / 'arm-none-eabi-nm', '--defined-only',
                                       elf], text=True)
    entries = {name: int(addr, 16) for addr, kind, name in
               (line.split() for line in symbols.splitlines()) if kind == 'T'}
    return binary.read_bytes(), entries


class InterruptTest(unittest.TestCase):
    def call_arm(self, name, arg=0):
        cpu = self.cpu
        cpu.reg_write(UC_ARM_REG_LR, STOP)
        cpu.reg_write(UC_ARM_REG_R0, arg)
        before = cpu.reg_read(UC_ARM_REG_CPSR)
        cpu.emu_start(self.entries[name], STOP, count=256)
        self.assertEqual(cpu.reg_read(UC_ARM_REG_PC), STOP, name)
        if name.startswith(('save_', 'restore_')):
            changed = before ^ cpu.reg_read(UC_ARM_REG_CPSR)
            self.assertEqual(changed & ~0xc0, 0, name)
        return cpu.reg_read(UC_ARM_REG_R0)

    def check_state(self, expected):
        self.assertEqual(self.cpu.reg_read(UC_ARM_REG_CPSR) & 0xff, self.mode | expected)
        self.assertEqual(self.call_arm('read_state'), expected)
        self.assertEqual(self.call_arm('irq_enabled'), not (expected & 0x80))
        self.assertEqual(self.call_arm('fiq_enabled'), not (expected & 0x40))
        self.assertEqual(self.cpu.reg_read(UC_ARM_REG_CPSR) & 0xff, self.mode | expected)

    def test_interrupts(self):
        for opt in ('-O0', '-O2'):
            with tempfile.TemporaryDirectory() as tmp:
                code, self.entries = build(Path(tmp), opt)
            self.cpu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
            self.cpu.ctl_set_cpu_model(UC_CPU_ARM_926)
            self.cpu.mem_map(BASE, 0x2000)
            self.cpu.mem_write(BASE, code)
            for mode, initial in product((0x13, 0x1f), MASKS):  # SVC, SYS
                self.mode = mode
                self.cpu.reg_write(UC_ARM_REG_CPSR, 0xa8000000 | mode | initial)
                self.cpu.reg_write(UC_ARM_REG_SP, BASE + 0x2000)
                self.check_state(initial)
                for outer, inner in product(MASKS, repeat=2):
                    with self.subTest(opt=opt, mode=mode, initial=initial,
                                      outer=outer, inner=inner):
                        first = self.call_arm('save_mask', outer)
                        self.assertEqual(first, initial)
                        self.check_state(initial | outer)
                        second = self.call_arm('save_mask', inner)
                        self.assertEqual(second, initial | outer)
                        self.check_state(initial | outer | inner)
                        self.call_arm('restore_mask', second)
                        self.check_state(initial | outer)
                        self.call_arm('restore_mask', first)
                        self.check_state(initial)

                saved = self.call_arm('save_legacy')
                self.assertEqual(saved, initial)
                self.check_state(0xc0)
                self.call_arm('restore_legacy', saved)
                self.check_state(initial)

                # Unrelated bits must never select Thumb or another CPU mode.
                self.assertEqual(self.call_arm('save_mask', 0xffffff3f), initial)
                self.check_state(initial)
                for target in MASKS:
                    self.call_arm('restore_mask', 0xffffff3f | target)
                    self.check_state(target)
                    self.call_arm('restore_mask', initial)
                    self.check_state(initial)


if __name__ == '__main__':
    unittest.main()

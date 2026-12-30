"""Offline ARM926 regression. No ELF, path or module selectors on the CLI."""
import hashlib
import os
from pathlib import Path
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory
import zlib

from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm_const import (UC_CPU_ARM_926, UC_ARM_REG_R0, UC_ARM_REG_R1,
    UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_R4, UC_ARM_REG_R11,
    UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_PC)

HERE = Path(__file__).resolve().parent
LAB = HERE.parent / 'elf'
ROOT = HERE.parents[2]
LOADER = ROOT / 'YILoader/module'
SDK = ROOT / 'BetterM1-SDK'
ELF = SDK / 'middleware/elf'
LOG = SDK / 'services/log'
SLOT, STACK, TOP = 0x15e2000, 0x15e6000, 0x15e6fe0
IMAGE, RESULT, SP, RETURN = 0x200000, 0x211000, 0x1ff000, 0x1ff100
CASES = {
    'hello': (LAB / 'module_entry.c', 42, b'hello'),
    'timer': (HERE / 'timer.c', 3, b'timer'),
    'memory': (HERE / 'memory.c', sum(0x5a ^ i for i in range(64)), b'memok'),
}
APPROVED = {
    'hello': 'ffb7aea8c27b1a9dc33185664b37386b9620c9df65fa12d35170da638c7f178e',
    'timer': 'e82020556a9c2e659e4f02dc40e243a1b38b3f81d03cedaa863c932960667ab3',
    'memory': 'fc7a66f8cd72811d0e9b702b51559f390ce96e85e8007e894fc66a2bf6e13adb',
}


def build(tmp):
    env = dict(os.environ, TEMP=str(tmp), TMP=str(tmp), TMPDIR=str(tmp))

    def compile_arm(name, *args):
        subprocess.run(['arm-none-eabi-gcc', '-mcpu=arm926ej-s', '-marm', '-Os',
                        '-Wall', '-Wextra', '-Werror', '-ffreestanding', '-nostdlib',
                        '-Wl,--build-id=none', '-I', LOADER, '-I', ELF, '-I', LOG / 'include',
                        *args, '-o', name], cwd=tmp, env=env, check=True)
        return (tmp / name).read_bytes()

    images = {name: compile_arm(name + '.elf', source, '-T', LAB / 'module.ld')
              for name, (source, _, _) in CASES.items()}
    runner = compile_arm('runner.elf', LAB / 'runner.c', LAB / 'invoke.S',
                         LOADER / 'module_loader.c', ELF / 'elf_loader.c', LOG / 'src/log.c',
                         '-Wl,-Ttext=0x100000,-e,run', '-lgcc')
    subprocess.run(['arm-none-eabi-objcopy', '-O', 'binary', 'runner.elf', 'runner.bin'],
                   cwd=tmp, env=env, check=True)
    return images, struct.unpack_from('<I', runner, 24)[0], (tmp / 'runner.bin').read_bytes()


def approve(name, image):
    digest = hashlib.sha256(image).hexdigest()
    if name not in CASES or APPROVED.get(name) != digest:
        raise ValueError(f'unapproved {name}: {digest}')


def test_policy(images):
    hello = images['hello']
    negatives = [('unknown', hello), ('timer', hello), ('hello', hello[:-1]),
                 ('hello', hello + b'\0'), ('hello', bytes([hello[0] ^ 1]) + hello[1:])]
    for name, image in negatives:
        try:
            approve(name, image)
        except ValueError:
            continue
        raise AssertionError(f'accepted invalid {name}')
    print('PASS: 5 unapproved inputs rejected before emulation')


def run():
    with TemporaryDirectory(dir=HERE) as tmp:
        images, start, runner = build(Path(tmp))
    for name, image in images.items():
        approve(name, image)
    test_policy(images)
    cpu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    cpu.ctl_set_cpu_model(UC_CPU_ARM_926)
    cpu.mem_map(0x100000, 0x120000)
    cpu.mem_map(SLOT, 0x5000)
    cpu.mem_write(0x100000, runner)
    cpu.mem_write(SLOT, b'\xcc' * 0x5000)
    hits = []

    def trace(u, addr, size, user):
        sp = u.reg_read(UC_ARM_REG_SP)
        if not STACK + 32 <= sp <= TOP or sp % 4:
            raise AssertionError(f'bad module SP: {sp:#x}')
        if addr == entry:
            hits.append(sp)

    cpu.hook_add(UC_HOOK_CODE, trace, begin=SLOT, end=STACK - 1)
    saved = range(UC_ARM_REG_R4, UC_ARM_REG_R11 + 1)
    regs = [UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_SP, UC_ARM_REG_LR]
    for cycle in range(1, 11):
        for name, (_, rc, log) in CASES.items():
            image = images[name]
            entry = struct.unpack_from('<I', image, 24)[0]
            cpu.mem_write(IMAGE, image)
            cpu.mem_write(RESULT, b'\xcd' * 16)
            hits.clear()
            for reg, value in zip(regs, [len(image), zlib.crc32(image), 0, RESULT, SP, RETURN]):
                cpu.reg_write(reg, value)
            for reg in saved:
                cpu.reg_write(reg, reg + cycle)
            # Same addresses, new code: discard Unicorn translated blocks, not slot data.
            cpu.ctl_remove_cache(SLOT, STACK)
            cpu.emu_start(start, RETURN, count=30_000_000)
            context = (cycle, name)
            assert hits == [TOP], (context, hits)
            assert cpu.reg_read(UC_ARM_REG_PC) == RETURN and cpu.reg_read(UC_ARM_REG_SP) == SP, context
            assert all(cpu.reg_read(reg) == reg + cycle for reg in saved), context
            assert cpu.reg_read(UC_ARM_REG_R0) == 0, context
            assert cpu.mem_read(STACK, 32) == b'\xa5' * 32, context
            assert cpu.mem_read(TOP, 32) == b'\x5a' * 32, context
            assert cpu.mem_read(RESULT, 16) == struct.pack('<i', rc) + log + b'\xcd' * 7, context
        print(f'{cycle:02d}: hello=42 timer=3 memory=6112 PASS')
    print('PASS: 30 ARM926 invocations in one slot')


if __name__ == '__main__':
    if len(sys.argv) != 1 or not __debug__:
        raise SystemExit('requires assertions and zero arguments')
    run()

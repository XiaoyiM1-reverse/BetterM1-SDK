"""Link and run the SDK formatter regression without startup or peripherals."""
from pathlib import Path
import subprocess
import tempfile

from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm_const import (UC_CPU_ARM_926, UC_ARM_REG_LR, UC_ARM_REG_PC,
                               UC_ARM_REG_R0, UC_ARM_REG_SP)

ROOT = Path(__file__).resolve().parents[1]
BASE, STOP, STACK = 0x10000, 0x30000, 0x50000


def check(capacity, directory, test):
    elf = directory / 'check.elf'
    binary = directory / 'check.bin'
    elog = ROOT.parents[1] / 'third_party/easylogger'
    subprocess.run([
        'arm-none-eabi-gcc', '-mcpu=arm926ej-s', '-marm', '-mfloat-abi=soft',
        '-Os', '-Wall', '-Werror', '-std=c11', '-ffreestanding', '-nostartfiles',
        '-ffunction-sections', '-fdata-sections', '--specs=nano.specs',
        f'-DBETTERM1_LOG_CAPACITY={capacity}u', '-Iinclude', '-Iconfig',
        f'-I{elog}/include', 'src/log.c', 'src/elog_port.c', elog / 'src/elog.c',
        elog / 'src/elog_utils.c', f'tests/{test}.c', 'tests/nano_traps.c',
        f'-Wl,-e,main,--gc-sections,--fatal-warnings,-Ttext={BASE:#x}', '-o', elf
    ], cwd=ROOT, check=True)
    subprocess.run(['arm-none-eabi-size', elf], check=True)
    subprocess.run(['arm-none-eabi-objcopy', '-O', 'binary', elf, binary], check=True)
    symbols = {}
    for line in subprocess.check_output(['arm-none-eabi-nm', elf], text=True).splitlines():
        fields = line.split()
        if len(fields) == 3:
            symbols[fields[2]] = int(fields[0], 16)
    if symbols['_end'] >= STOP:
        raise RuntimeError('image exceeds simulation region')

    cpu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    cpu.ctl_set_cpu_model(UC_CPU_ARM_926)
    cpu.mem_map(BASE, STOP - BASE)
    cpu.mem_write(BASE, binary.read_bytes())  # remaining BSS starts zeroed
    cpu.mem_map(STACK - 8192, 8192)
    cpu.reg_write(UC_ARM_REG_SP, STACK)
    cpu.reg_write(UC_ARM_REG_LR, STOP)

    def reject_heap(uc, address, size, name):
        raise RuntimeError(f'heap call: {name}')

    for name in ('_malloc_r', '_calloc_r', '_realloc_r', '_sbrk_r', '_sbrk'):
        if name in symbols:
            cpu.hook_add(UC_HOOK_CODE, reject_heap, name, symbols[name], symbols[name])

    # Trace every formatter instruction. Skip SP sampling in the much longer
    # FIFO stress test, whose stack is dominated by its reference arrays.
    low = STACK

    def trace(uc, address, size, data):
        nonlocal low
        low = min(low, uc.reg_read(UC_ARM_REG_SP))

    if test == 'test_easylogger':
        cpu.hook_add(UC_HOOK_CODE, trace)
    cpu.emu_start(symbols['main'], STOP, count=300_000_000)
    if cpu.reg_read(UC_ARM_REG_PC) != STOP or cpu.reg_read(UC_ARM_REG_SP) != STACK:
        raise RuntimeError('did not return cleanly')
    result = cpu.reg_read(UC_ARM_REG_R0)
    if result:
        raise RuntimeError(f'{test}.c failed at line {result}')
    stack = f'; observed stack peak {STACK - low} bytes' if low < STACK else ''
    print(f'{test} {capacity} bytes: PASS{stack}', flush=True)


if __name__ == '__main__':
    with tempfile.TemporaryDirectory(dir=ROOT) as temp:
        for capacity in (256, 2048):
            check(capacity, Path(temp), 'test_log')
            check(capacity, Path(temp), 'test_easylogger')

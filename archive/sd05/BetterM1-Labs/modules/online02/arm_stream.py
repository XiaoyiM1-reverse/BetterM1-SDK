"""In-process serial peer. Only transport timing and the physical link are simulated."""
from functools import lru_cache
from pathlib import Path
import subprocess
import tempfile

from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_PROT_READ, UC_PROT_EXEC, UC_PROT_WRITE
from unicorn.arm_const import (UC_CPU_ARM_926, UC_ARM_REG_LR, UC_ARM_REG_PC,
                               UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_SP)

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
LOADER = ROOT / 'YILoader'
TEXT, RAM, STACK = 0x100000, 0x200000, 0x500000
RETURN = RAM - 4
OUT = STACK + 8
MAX_FRAME = 140


@lru_cache(maxsize=1)
def build():
    online = LOADER / 'loader/online'
    frames = LOADER / 'monitor/transport'
    stream = LOADER / 'transport/online'
    with tempfile.TemporaryDirectory(dir=HERE) as tmp:
        subprocess.run([
            'arm-none-eabi-gcc', '-mcpu=arm926ej-s', '-marm', '-Os', '-Wall', '-Werror',
            '-ffreestanding', '-nostdlib', '-I', online, '-I', frames,
            stream / 'stream.c', frames / 'yl_frame.c', online / 'yl_online.c',
            f'-Wl,-Ttext={TEXT:#x},-Tdata={RAM:#x},-e,yl_stream_byte', '-lgcc', '-o', 'peer.elf'
        ], cwd=tmp, check=True)
        table = subprocess.check_output(['arm-none-eabi-nm', '--defined-only', 'peer.elf'],
                                        cwd=tmp, text=True)
        symbols = {name: int(addr, 16) for addr, _, name in
                   (line.split() for line in table.splitlines())}
        subprocess.run(['arm-none-eabi-objcopy', '-O', 'binary', 'peer.elf', 'peer.bin'],
                       cwd=tmp, check=True)
        return symbols, (Path(tmp) / 'peer.bin').read_bytes()


class ArmPeer:
    def __init__(self):
        self.symbols, binary = build()
        self.cpu = cpu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
        cpu.ctl_set_cpu_model(UC_CPU_ARM_926)
        cpu.mem_map(TEXT, RAM - TEXT, UC_PROT_READ | UC_PROT_EXEC)
        cpu.mem_map(RAM, STACK + 4096 - RAM, UC_PROT_READ | UC_PROT_WRITE)
        cpu.mem_write(TEXT, binary)
        self.reset()

    def call(self, name):
        cpu = self.cpu
        cpu.reg_write(UC_ARM_REG_SP, STACK)
        cpu.reg_write(UC_ARM_REG_LR, RETURN)
        cpu.emu_start(self.symbols[name], RETURN, count=10_000_000)
        if cpu.reg_read(UC_ARM_REG_PC) != RETURN or cpu.reg_read(UC_ARM_REG_SP) != STACK:
            raise AssertionError(f'{name}: instruction limit or stack imbalance')

    def reset(self):
        self.call('yl_stream_reset')

    def feed(self, data):
        replies = bytearray()
        for byte in data:
            self.cpu.reg_write(UC_ARM_REG_R0, byte)
            self.cpu.reg_write(UC_ARM_REG_R1, OUT)
            self.call('yl_stream_byte')
            size = self.cpu.reg_read(UC_ARM_REG_R0)
            if size > MAX_FRAME:
                raise AssertionError(f'oversize reply: {size}')
            if size:
                replies.extend(self.cpu.mem_read(OUT, size))
        return replies


class SerialLink:
    def __init__(self, peer):
        self.peer = peer
        self.rx = bytearray()
        self.requests = []
        self.fault = None

    def write(self, data):
        frame = bytearray(data)
        self.requests.append(frame[3])
        if self.fault:
            self.fault(frame)
        self.rx.extend(self.peer.feed(frame))
        return len(data)

    def read(self, size):
        n = min(size, 7)  # force short reads, including across header boundaries
        result = bytes(self.rx[:n])
        del self.rx[:n]
        return result

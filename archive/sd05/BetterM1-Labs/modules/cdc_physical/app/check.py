"""Offline regression for the default-denied ARM CDC TEST.ELF (requires Unicorn)."""

import argparse
from pathlib import Path
import struct

from build import ALIAS, BASE, GUARD, validate_elf


def validate_rejections(blob):
    phoff = struct.unpack_from("<I", blob, 28)[0]
    rw = phoff + 32
    rw_va = struct.unpack_from("<I", blob, rw + 8)[0]
    for offset, value in (
        (24, BASE | 1),                          # Thumb entry
        (phoff + 24, 7),                         # Writable code
        (rw + 12, rw_va - ALIAS),                # Incorrect LMA
        (rw + 20, GUARD + ALIAS - rw_va + 1),    # Cross stack guard by one byte
    ):
        wrong = bytearray(blob)
        struct.pack_into("<I", wrong, offset, value)
        try:
            validate_elf(wrong)
        except ValueError:
            continue
        raise RuntimeError(f"validator accepted corrupt header at offset {offset}")


def execute(blob):
    from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_PROT_EXEC, UC_PROT_READ
    from unicorn.arm_const import (
        UC_ARM_REG_CPSR, UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_SP,
    )

    uc = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    sentinel = 0x04000000
    uc.mem_map(sentinel, 0x1000, UC_PROT_READ | UC_PROT_EXEC)
    uc.mem_map(BASE + ALIAS - 0x1000, 0x12000)
    uc.mem_map(BASE, 0x10000)

    phoff = struct.unpack_from("<I", blob, 28)[0]
    for i in (0, 1):
        _, off, va, _, filesz, memsz, flags, _ = struct.unpack_from("<8I", blob, phoff + 32 * i)
        dst = va if flags == 6 else va + ALIAS
        uc.mem_write(dst, blob[off:off + filesz] + b"\0" * (memsz - filesz))
        if flags == 5:
            # Unicorn does not alias host mappings; mirror the loaded bytes.
            uc.mem_write(va, bytes(uc.mem_read(dst, memsz)))
    uc.mem_protect(BASE, 0x10000, UC_PROT_READ | UC_PROT_EXEC)

    stack_top = BASE + ALIAS + 0x10000
    guards = [BASE + ALIAS - 32, GUARD + ALIAS, stack_top]
    for addr in guards:
        uc.mem_write(addr, b"\xa6" * 32)
    uc.reg_write(UC_ARM_REG_CPSR, 0xD3)
    uc.reg_write(UC_ARM_REG_SP, stack_top)
    uc.reg_write(UC_ARM_REG_LR, sentinel)
    uc.reg_write(UC_ARM_REG_R0, 0)
    # No SD, USB, or other MMIO pages are mapped.
    uc.emu_start(BASE, sentinel, count=10000)
    if (uc.reg_read(UC_ARM_REG_PC), uc.reg_read(UC_ARM_REG_SP), uc.reg_read(UC_ARM_REG_R0)) != (
        sentinel, stack_top, 0xFFFFFFFF,
    ):
        raise RuntimeError("default gated firmware did not return -1 with the AAPCS stack intact")
    if any(uc.mem_read(addr, 32) != b"\xa6" * 32 for addr in guards):
        raise RuntimeError("ELF execution modified a guard")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path)
    blob = parser.parse_args().elf.read_bytes()
    validate_elf(blob)
    validate_rejections(blob)
    execute(blob)
    print("PASS: ELF contract, 4 malformed header rejections, ARM board-denied return, intact guards")


if __name__ == "__main__":
    main()

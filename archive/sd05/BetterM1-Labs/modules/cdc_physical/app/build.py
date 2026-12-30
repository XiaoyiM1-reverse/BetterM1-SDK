"""Cross-build and validate the freestanding physical CDC TEST.ELF offline."""

import argparse
import os
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile


APP = Path(__file__).resolve().parent
WORKSPACE = APP.parents[3]
BASE = 0x015E4000
ALIAS = 0x40000000
GUARD = 0x015F1FE0
MAX_FILE_SIZE = 65536


def number(lo, hi):
    def parse(text):
        try:
            n = int(text, 0)
        except ValueError as exc:
            raise argparse.ArgumentTypeError(f"expected an integer: {text}") from exc
        if not lo <= n <= hi:
            raise argparse.ArgumentTypeError(f"value must be in [{lo}, {hi}]")
        return n

    return parse


def validate_elf(blob):
    """Validate the specific ELF contract consumed by the physical stage."""
    if not 52 <= len(blob) <= MAX_FILE_SIZE or blob[:9] != b"\x7fELF\x01\x01\x01\0\0":
        raise ValueError("expected ELF32 little-endian System V image <= 64 KiB")
    kind, machine, version, entry, phoff, _, flags, ehsize, phentsize, phnum, *_ = (
        struct.unpack_from("<HHIIIIIHHHHHH", blob, 16)
    )
    if (kind, machine, version, entry, flags & ~0x200) != (2, 40, 1, BASE, 0x05000000):
        raise ValueError("expected static ARM EABI5 EXEC at the slot base")
    if (ehsize, phentsize, phnum) != (52, 32, 2) or not (
        phoff >= ehsize and phoff % 4 == 0 and phoff + phnum * phentsize <= len(blob)
    ):
        raise ValueError("expected exactly two in-file program headers")

    segments = []
    for i, perm in enumerate((5, 6)):
        ptype, off, va, pa, filesz, memsz, pflags, align = struct.unpack_from(
            "<8I", blob, phoff + i * phentsize
        )
        if (ptype, pflags) != (1, perm) or va != pa or not (
            0 <= filesz <= memsz and memsz and off <= len(blob) and off + filesz <= len(blob)
        ):
            raise ValueError(f"invalid PT_LOAD #{i}")
        if align > 1 and (align & (align - 1) or (va ^ off) & (align - 1)):
            raise ValueError(f"invalid alignment in PT_LOAD #{i}")
        canonical = va - (ALIAS if perm == 6 else 0)
        if canonical % 32 or not BASE <= canonical < canonical + memsz <= GUARD:
            raise ValueError(f"PT_LOAD #{i} leaves its slot or reaches the stack guard")
        segments.append((va, filesz, memsz, canonical))

    rx, rw = segments
    if rx[0] != BASE or rx[1] < 4 or rw[1] == rw[2] or rx[3] + rx[2] > rw[3]:
        raise ValueError("entry is outside RX, RW has no BSS, or canonical loads overlap")
    return tuple((va, filesz, memsz) for va, filesz, memsz, _ in segments)


def build(args, *, active_tag=None):
    gcc = shutil.which(args.cc)
    if gcc is None:
        raise ValueError(f"compiler not found: {args.cc}")
    tiny = args.sdk.resolve() / "third_party" / "tinyusb" / "src"
    yl = args.yiloader.resolve() / "module"
    sources = [APP / name for name in ("entry.c", "descriptors.c", "runtime.c")]
    board = APP.parent / 'board/board.c'
    link_flags = []
    if active_tag is not None:
        if (args.oneshot or args.gated or getattr(args, 'hosted_model', False) or
                not 0 < active_tag <= 0xffffffff):
            raise ValueError('hosted active requires an exclusive profile and a nonzero u32 tag')
        board = APP.parents[1] / 'usb_hosted/active_board.c'
        sources.append(APP.parents[1] / 'usb_gate/gate.c')
        link_flags.append('-Wl,--defsym,HOSTED_ACTIVE=1')
    sources += [board, APP.parent / 'dcd/dcd_m1.c']
    sources += [tiny / name for name in (
        "tusb.c", "common/tusb_fifo.c", "device/usbd.c", "class/cdc/cdc_device.c"
    )]
    for path in [*sources, yl / "module_abi.h"]:
        if not path.is_file():
            raise ValueError(f"missing build source/header: {path}")

    cpu = ["-mcpu=arm926ej-s", "-marm", "-mfloat-abi=soft", "-mlittle-endian"]
    flags = [
        *cpu, "-std=c11", "-Os", "-g0", "-ffreestanding", "-fno-builtin",
        "-fno-tree-loop-distribute-patterns", "-ffunction-sections", "-fdata-sections",
        "-fno-common", "-fno-unwind-tables", "-fno-asynchronous-unwind-tables",
        "-Wall", "-Wextra", "-Werror",
        "-I", str(APP), "-I", str(yl), "-isystem", str(tiny),
        "-I", str(args.sdk.resolve()/'bsp/usb/board/include'),
        f"-DCDC_PHYSICAL_VID={args.vid}", f"-DCDC_PHYSICAL_PID={args.pid}",
        f"-DCDC_PHYSICAL_RUN_MS={args.run_ms}u",
    ]
    if active_tag is not None:
        flags += ['-DCDC_GATE=1', '-DHOSTED_DIAG', '-DHOSTED_ACTIVE',
                  '-DM1_DCD_EXPERIMENTAL_ALIAS=1', f'-DLC_RUN_TAG={active_tag}u',
                  '-I', str(args.sdk.resolve()/'core/include')]
    if args.oneshot:
        flags += ['-DM1_F2_ONESHOT=1', '-DM1_DCD_EXPERIMENTAL_ALIAS=1']
    if getattr(args,'hosted_model',False):
        if args.oneshot or args.gated:
            raise ValueError('hosted model is exclusive')
        flags += ['-DHOSTED_BUS_MODEL','-DM1_DCD_EXPERIMENTAL_ALIAS=1']
        sources[sources.index(APP.parent/'board/board.c')] = APP.parents[1]/'usb_hosted/model_board.c'
    if args.gated:
        if not args.oneshot:
            raise ValueError('--gated requires --oneshot')
        sources.append(APP.parents[1]/'usb_gate/gate.c')
        flags += ['-DCDC_GATE=1','-DLC_RUN_TAG=0x43444332u','-I',str(args.sdk.resolve()/'core/include')]
    out = args.out_dir.resolve()
    out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="build-", dir=out) as tmp:
        work = Path(tmp)
        objects = []
        for i, source in enumerate(sources):
            obj = work / f"{i}-{source.stem}.o"
            subprocess.run([gcc, *flags, "-c", str(source), "-o", str(obj)], check=True)
            objects.append(obj)

        elf = work / "TEST.ELF"
        map_path = work / "TEST.map"
        subprocess.run([
            gcc, *cpu, "-nostdlib", "-static", *link_flags, "-T", str(APP / "module.ld"),
            "-Wl,--gc-sections,--build-id=none,--strip-all,--no-undefined",
            "-Xlinker", "-Map", "-Xlinker", str(map_path),
            *map(str, objects), "-lgcc", "-o", str(elf),
        ], check=True)
        blob = elf.read_bytes()
        loads = validate_elf(blob)
        map_path.replace(out / map_path.name)
        elf.replace(out / elf.name)

    print(f"{out / elf.name}: {len(blob)} B; entry 0x{BASE:08x}")
    for segment, (addr, filesz, memsz) in zip(("RX", "RW"), loads):
        print(f"  {segment} VMA=LMA=0x{addr:08x}, file={filesz} B, memory={memsz} B")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--vid", required=True, type=number(1, 0xFFFE))
    parser.add_argument("--pid", required=True, type=number(0, 0xFFFF))
    parser.add_argument("--cc", default=os.environ.get("ARM_GCC", "arm-none-eabi-gcc"))
    parser.add_argument("--sdk", type=Path, default=WORKSPACE / "BetterM1-SDK")
    parser.add_argument("--yiloader", type=Path, default=WORKSPACE / "YILoader")
    parser.add_argument("--out-dir", type=Path,
                        default=APP.parents[2] / "out" / "cdc-physical-app")
    parser.add_argument("--run-ms", type=number(1, 0x7FFFFFFF), default=120000)
    parser.add_argument('--oneshot', action='store_true', help='experimental f2 USB MMIO, terminal session')
    parser.add_argument('--gated', action='store_true', help='wait for f2 plug interception before one-shot CDC')
    parser.add_argument('--hosted-model', action='store_true', help='offline only: emulated ownership provider')
    args = parser.parse_args()
    try:
        build(args)
    except (OSError, ValueError, subprocess.CalledProcessError) as exc:
        parser.exit(1, f"build failed: {exc}\n")


if __name__ == "__main__":
    main()

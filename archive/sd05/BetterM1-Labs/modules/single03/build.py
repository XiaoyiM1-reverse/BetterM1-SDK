"""Build one fixed DBG2 PLUS image. No SD stack, ELF loader or external guest."""
import hashlib
import os
from pathlib import Path
import struct
import subprocess

HERE = Path(__file__).resolve().parent
OUT = HERE.parents[1] / 'out/single03'
SDK = HERE.parents[2] / 'BetterM1-SDK'
YL = SDK.parent / 'YILoader'
ELF = OUT / 'single03.elf'
BIN = OUT / 'M1PLUS.BIN'


def symbols():
    lines = subprocess.check_output(['arm-none-eabi-nm', '--defined-only', ELF], text=True)
    return {x[2]: int(x[0], 16) for line in lines.splitlines() if len(x := line.split()) == 3}


def build():
    OUT.mkdir(parents=True, exist_ok=True)
    debug = HERE.parent / 'debug02'
    usb = HERE.parent / 'usb_sdk'
    phy = SDK / 'middleware/tinyusb/physical'
    tiny = SDK / 'third_party/tinyusb/src'
    board = SDK / 'bsp/usb/board/physical'
    wire, frame, online = YL/'transport/online', YL/'monitor/transport', YL/'loader/online'
    inc = [wire, frame, online, SDK/'services/debug/include', phy/'include', board/'include',
           SDK/'bsp/usb/board/include', SDK/'bsp/usb/fotg210/include', SDK/'core/include',
           SDK/'services/trace/include']
    src = [YL/'platform/hosted_f2/boot02_entry.S', HERE/'host.c', HERE/'fixed.S',
           HERE.parent/'p1a_logger/f2.c', debug/'session.c', debug/'demo.c',
           SDK/'services/debug/src/debug.c', wire/'stream.c', frame/'yl_frame.c', online/'yl_online.c',
           usb/'board_adapter.c', usb/'report.c', board/'m1_usb_physical.c',
           SDK/'bsp/usb/fotg210/src/dcd_fotg210.c', phy/'m1_cdc.c', phy/'descriptors.c',
           SDK/'services/trace/src/trace.c']
    src += [tiny/name for name in ('tusb.c','common/tusb_fifo.c','device/usbd.c','class/cdc/cdc_device.c')]
    env = dict(os.environ, TMP=str(OUT), TEMP=str(OUT), TMPDIR=str(OUT))
    subprocess.run([os.getenv('ARM_GCC', 'arm-none-eabi-gcc'), '-mcpu=arm926ej-s', '-marm',
        '-mfloat-abi=soft', '-mno-unaligned-access', '-std=c11', '-Os', '-ffreestanding',
        '-fno-builtin', '-fno-unwind-tables', '-fno-asynchronous-unwind-tables',
        '-ffunction-sections', '-fdata-sections', '-fno-common', '-Wall', '-Wextra', '-Werror',
        '-DYL_SINGLE_SLOT=1', '-DYL_DEBUG02', '-DBM_DEBUG_ENABLED=1', '-DCDC_PHYSICAL_VID=0xfffe',
        '-DCDC_PHYSICAL_PID=0x0cdc', '-ffile-prefix-map='+str(debug)+'=debug02',
        *['-I'+str(x) for x in inc], '-isystem', tiny, *src, '-nostartfiles',
        '--specs=nano.specs', '-static', '-T', HERE/'single.ld',
        '-Wl,-z,max-page-size=4,-z,noexecstack,--gc-sections,--build-id=none,--no-undefined',
        '-Wl,-Map,single03.map', '-o', ELF], cwd=OUT, env=env, check=True)
    subprocess.run(['arm-none-eabi-size','-A',ELF], check=True)
    subprocess.run(['arm-none-eabi-objcopy','-O','binary',ELF,'raw.bin'], cwd=OUT, check=True)
    sy = symbols()
    raw = (OUT/'raw.bin').read_bytes()
    size = len(raw) + 32
    if (size != 0x1a020 or sy['_start'] != 0x015da020 or sy['__image_end'] != 0x015f4020
            or any(raw[sy['__bss_start__']-0x415da020:]) or any(raw[0x9fc0:0x9fe0])
            or not {'yl_entry', 'task', 'run_fixed', 'main', 'debug_service'} <= sy.keys()
            or {'yl_hosted_model_invoke', 'd_fat_run', 'yl_set_sd'} & sy.keys()):
        raise ValueError('bad PLUS span, padding, fixed entry or transport')
    words = [0x4c50314d, 1, size, 0xc15da000, 0xc15da020, 0, 0x32662d32, 0]
    words[5] = (-sum(words) - sum(struct.unpack(f'<{len(raw)//4}I',raw))) & 0xffffffff
    image = struct.pack('<8I',*words) + raw
    BIN.write_bytes(image)
    print(f'{BIN.name}: {size} bytes; RW spare {sy["__stack_guard"]-sy["__bss_end__"]}; '
          f'SHA256 {hashlib.sha256(image).hexdigest()}')


if __name__ == '__main__':
    build()

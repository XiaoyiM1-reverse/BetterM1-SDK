"""Standalone DBG2 variant of online02/build_receiver.py (same P1-A slot)."""
import os
from pathlib import Path
import subprocess

HERE = Path(__file__).resolve().parent
OUT = HERE / 'out'
SDK = HERE.parents[2] / 'BetterM1-SDK'
YL = SDK.parent / 'YILoader'


def build():
    OUT.mkdir(exist_ok=True)
    logger = HERE.parent / 'p1a_logger'
    adapter = HERE.parent / 'usb_sdk'
    board = SDK / 'bsp/usb/board/physical'
    phy = SDK / 'middleware/tinyusb/physical'
    tiny = SDK / 'third_party/tinyusb/src'
    debug = SDK / 'services/debug'
    wire = YL / 'transport/online'
    frame = YL / 'monitor/transport'
    online = YL / 'loader/online'
    inc = [wire, frame, online, debug/'include', phy/'include', board/'include',
           SDK/'bsp/usb/board/include', SDK/'bsp/usb/fotg210/include', SDK/'core/include',
           SDK/'services/trace/include']
    src = [SDK/'startup/startup.S', logger/'f2.c', HERE/'session.c', HERE/'demo.c',
           debug/'src/debug.c', wire/'stream.c', frame/'yl_frame.c', online/'yl_online.c',
           adapter/'board_adapter.c', adapter/'report.c', board/'m1_usb_physical.c',
           SDK/'bsp/usb/fotg210/src/dcd_fotg210.c', phy/'m1_cdc.c', phy/'descriptors.c',
           SDK/'services/trace/src/trace.c']
    src += [tiny/name for name in ('tusb.c','common/tusb_fifo.c','device/usbd.c','class/cdc/cdc_device.c')]
    env = dict(os.environ, TMP=str(OUT), TEMP=str(OUT), TMPDIR=str(OUT))
    subprocess.run([os.getenv('ARM_GCC', 'arm-none-eabi-gcc'), '-mcpu=arm926ej-s', '-marm',
        '-mfloat-abi=soft', '-mno-unaligned-access', '-std=c11', '-Os', '-ffreestanding',
        '-fno-builtin', '-fno-unwind-tables', '-fno-asynchronous-unwind-tables',
        '-ffunction-sections', '-fdata-sections', '-fno-common', '-Wall', '-Wextra', '-Werror',
        '-DYL_DEBUG02', '-DBM_DEBUG_ENABLED=1', '-DCDC_PHYSICAL_VID=0xfffe',
        '-DCDC_PHYSICAL_PID=0x0cdc', '-ffile-prefix-map='+str(HERE)+'=debug02',
        *['-I'+str(x) for x in inc], '-isystem', tiny, *src, '-nostartfiles',
        '--specs=nano.specs', '-static', '-T', SDK/'startup/returnable.ld',
        '-Wl,-z,max-page-size=4,-z,noexecstack,--gc-sections,--build-id=none,--no-undefined',
        '-Wl,-Map,DEBUG.map', '-o', 'DEBUG.debug.elf'], cwd=OUT, env=env, check=True)
    subprocess.run(['arm-none-eabi-strip','-s','-o','DEBUG.ELF','DEBUG.debug.elf'], cwd=OUT, check=True)
    subprocess.run(['arm-none-eabi-readelf','-l','DEBUG.ELF'], cwd=OUT, check=True)


if __name__ == '__main__':
    build()

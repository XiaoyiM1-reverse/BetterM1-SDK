"""Build a standalone P1-A LOGGER.ELF using only Labs and SDK sources."""
from pathlib import Path
import os
import subprocess

HERE = Path(__file__).resolve().parent
SDK = HERE.parents[2] / 'BetterM1-SDK'
OUT = HERE / 'out'


def build(online=False):
    OUT.mkdir(exist_ok=True)
    usb = SDK / 'bsp/usb'
    board = usb / 'board/physical'
    phy = SDK / 'middleware/tinyusb/physical'
    tiny = SDK / 'third_party/tinyusb/src'
    trace = SDK / 'services/trace'
    log = SDK / 'services/log'
    elog = SDK / 'third_party/easylogger'
    startup = SDK / 'startup'
    adapter = HERE.parent / 'usb_sdk'
    inc = [phy/'include', board/'include', usb/'board/include', usb/'fotg210/include',
           SDK/'core/include', trace/'include', log/'include', log/'config', elog/'include']
    src = [startup/'startup.S', HERE/'f2.c', HERE/'session.c', HERE/'logger.c', HERE/'yl_frame.c',
           adapter/'board_adapter.c', adapter/'report.c', board/'m1_usb_physical.c',
           usb/'fotg210/src/dcd_fotg210.c', phy/'m1_cdc.c', phy/'descriptors.c', trace/'src/trace.c',
           log/'src/log.c', log/'src/elog_port.c', elog/'src/elog.c', elog/'src/elog_utils.c',
           log/'tests/nano_traps.c']
    if online:
        yl = SDK.parent/'YILoader'
        wire = yl/'transport/online'
        frame = yl/'monitor/transport'
        inc = [HERE, wire, frame, *inc]
        src = src[:3] + [HERE.parent/'online02/receiver.c', wire/'stream.c',
                         frame/'yl_frame.c', yl/'loader/online/yl_online.c'] + src[5:12]
    src += [tiny/name for name in ('tusb.c','common/tusb_fifo.c','device/usbd.c','class/cdc/cdc_device.c')]
    env = dict(os.environ, TMP=str(OUT), TEMP=str(OUT), TMPDIR=str(OUT))
    subprocess.run([os.getenv('ARM_GCC','arm-none-eabi-gcc'), '-mcpu=arm926ej-s', '-marm',
        '-mfloat-abi=soft','-mno-unaligned-access','-std=c11','-Os','-ffreestanding','-fno-builtin',
        '-fno-unwind-tables','-fno-asynchronous-unwind-tables','-ffunction-sections','-fdata-sections',
        '-fno-common','-Wall','-Wextra','-Werror', *['-I'+str(x) for x in inc], '-isystem', tiny,
        '-DCDC_PHYSICAL_VID=0xfffe','-DCDC_PHYSICAL_PID=0x0cdc', *src, '-nostartfiles',
        '--specs=nano.specs','-static','-T',startup/'returnable.ld',
        '-Wl,-z,max-page-size=4,-z,noexecstack,--gc-sections,--build-id=none,--no-undefined',
        '-Wl,-Map,LOGGER.map','-o','LOGGER.debug.elf'], cwd=OUT, env=env, check=True)
    subprocess.run(['arm-none-eabi-strip','-s','-o','LOGGER.ELF','LOGGER.debug.elf'], cwd=OUT, check=True)
    subprocess.run(['arm-none-eabi-readelf','-l','LOGGER.ELF'], cwd=OUT, check=True)


if __name__ == '__main__':
    build()

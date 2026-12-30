"""Offline ARM926 build; generated files stay under resident04/out."""
import os
from pathlib import Path
import subprocess
import struct
from hashlib import sha256

HERE = Path(__file__).resolve().parent
OUT = HERE/'out'
BIN = OUT/'M1PLUS.BIN'
ELF = OUT/'resident04.elf'
SDK = HERE.parents[2]/'BetterM1-SDK'
YL = SDK.parent/'YILoader'


def symbols():
    text = subprocess.check_output(['arm-none-eabi-nm', '--defined-only', ELF], text=True)
    return {a[2]: int(a[0], 16) for line in text.splitlines() if len(a := line.split()) == 3}


def build(snapshot=False):
    OUT.mkdir(exist_ok=True)
    single, debug, usb = (HERE.parent/x for x in ('single03','debug02','usb_sdk'))
    phy = SDK/'middleware/tinyusb/physical'
    tiny = SDK/'third_party/tinyusb/src'
    board = SDK/'bsp/usb/board/physical'
    wire, frame, online = YL/'transport/online', YL/'monitor/transport', YL/'loader/online'
    inc = [wire, frame, online, SDK/'services/debug/include', phy/'include', board/'include',
           SDK/'bsp/usb/board/include', SDK/'bsp/usb/fotg210/include', SDK/'core/include',
           SDK/'services/trace/include']
    src = [YL/'platform/hosted_f2/boot02_entry.S', single/'host.c', single/'fixed.S',
           HERE.parent/'p1a_logger/f2.c', debug/'session.c', HERE/'resident.c',
           SDK/'services/debug/src/debug.c', wire/'stream.c', frame/'yl_frame.c',
           usb/'board_adapter.c', usb/'report.c', board/'m1_usb_physical.c',
           SDK/'bsp/usb/fotg210/src/dcd_fotg210.c', phy/'m1_cdc.c', phy/'descriptors.c',
           SDK/'services/trace/src/trace.c']
    src += [tiny/name for name in ('tusb.c','common/tusb_fifo.c','device/usbd.c','class/cdc/cdc_device.c')]
    script=single/'single.ld'
    extra=[]
    if snapshot:
        host=YL/'platform/hosted_f2'
        sd=SDK/'bsp/sd'
        fat=SDK/'middleware/fatfs'
        ff=SDK/'third_party/fatfs/source'
        inc.extend([SDK/'bsp/include',sd/'include',fat/'include',ff])
        src[1]=host/'lab2d_storage.c'
        pins=[]
        for name,digest in [('hello','8b2d9f3b972e87f8a6d6822254e46431a9757537ac601ed6d7c25fec25df6edb'),('timer','fee1cbb17d538e910b35b8ab284f5b79b9361d6c48cc84ebd4a86c158270ae33')]:
            data=(YL/'out/p1a-rc/experiments'/(name+'.elf')).read_bytes()
            if sha256(data).hexdigest()!=digest: raise ValueError(name)
            pins.append('static const unsigned char ref_'+name+'[] = {'+','.join(map(str,data))+'};')
            unit=OUT/(name+'_fixed.c')
            unit.write_text('#define main fixed_'+name+'\n#include "'+(HERE.parent/'p1a_basic'/(name+'.c')).as_posix()+'"\n')
            src.append(unit)
        (OUT/'pins.h').write_text('\n'.join(pins))
        inc.append(OUT)
        src.append(SDK/'bsp/timer/m1_timer.c')
        src.extend([host/'snapshot/snapshot.c',sd/'src/blockdev.c',sd/'src/sd_poll.c',fat/'diskio.c',ff/'ff.c'])
        extra=['-save-temps=obj','-DYL_SD_SNAPSHOT','-DBETTERM1_FATFS_READONLY=1','-DBUILD_ID=0x05000001u']
        script=host/'snapshot/snapshot.ld'
    env = dict(os.environ, TMP=str(OUT), TEMP=str(OUT), TMPDIR=str(OUT))
    subprocess.run([os.getenv('ARM_GCC', 'arm-none-eabi-gcc'), '-mcpu=arm926ej-s', '-marm',
        '-mfloat-abi=soft', '-mno-unaligned-access', '-std=c11', '-Os', '-ffreestanding',
        '-fno-builtin', '-fno-unwind-tables', '-fno-asynchronous-unwind-tables',
        '-ffunction-sections', '-fdata-sections', '-fno-common', '-Wall', '-Wextra', '-Werror',
        '-DYL_SINGLE_SLOT=1', '-DYL_DEBUG02', '-DYL_RAM4', '-DBM_DEBUG_ENABLED=1',
        '-DCDC_PHYSICAL_VID=0xfffe', '-DCDC_PHYSICAL_PID=0x0cdc', '-ffile-prefix-map='+str(HERE)+'=resident04',
        *['-I'+str(x) for x in inc], '-isystem', tiny, *src, '-nostartfiles',
        '--specs=nano.specs', '-static', '-T', script, *extra,
        '-Wl,-z,max-page-size=4,-z,noexecstack,--gc-sections,--build-id=none,--no-undefined',
        '-Wl,-Map,resident04.map', '-o', ELF], cwd=OUT, env=env, check=True)
    subprocess.run(['arm-none-eabi-size','-A',ELF], check=True)
    subprocess.run(['arm-none-eabi-objcopy','-O','binary',ELF,'raw.bin'], cwd=OUT, check=True)
    sy = symbols()
    raw = (OUT/'raw.bin').read_bytes()
    size = len(raw) + 32
    if (size != 0x1a020 or sy['_start'] != 0x015da020 or sy['__image_end'] != 0x015f4020
            or any(raw[sy['__bss_start__']-0x415da020:]) or any(raw[0x9fc0:0x9fe0])
            or not {'yl_entry', 'task', 'run_fixed', 'main', 'debug_service', 'slots'} <= sy.keys()
            or {'yl_hosted_model_invoke', 'd_fat_run', 'f_write','disk_write'} & sy.keys()
            or ('yl_set_sd' in sy) != snapshot):
        raise ValueError('bad PLUS span, padding, fixed entry or transport')
    words = [0x4c50314d, 1, size, 0xc15da000, 0xc15da020, 0, 0x32662d32, 0]
    words[5] = (-sum(words) - sum(struct.unpack(f'<{len(raw)//4}I',raw))) & 0xffffffff
    image = struct.pack('<8I',*words) + raw
    BIN.write_bytes(image)
    print(f'{BIN.name}: {size} bytes; RW spare {sy["__stack_guard"]-sy["__bss_end__"]}; '
          f'SHA256 {sha256(image).hexdigest()}')


if __name__ == '__main__':
    import sys
    if '--sd' in sys.argv:
        OUT=HERE/'out05'
        BIN=OUT/'M1PLUS.BIN'
        ELF=OUT/'sd05.elf'
        build(True)
    else:
        build()

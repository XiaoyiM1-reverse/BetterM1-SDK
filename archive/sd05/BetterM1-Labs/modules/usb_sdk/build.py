"""Build and verify a paired SDK Echo candidate using the frozen hosted harness."""
import hashlib
import json
import os
from pathlib import Path
import secrets
import subprocess
import sys
import zipfile

HERE = Path(__file__).resolve().parent
LAB = HERE.parents[1]
CDC = HERE.parent / 'cdc_physical'
sys.path[:0] = [str(HERE.parent/'usb_hosted'), str(CDC)]
import active
from app.build import validate_elf


def guest(out, tag, *, application=None):
    sdk = active.SDK
    usb = sdk/'bsp/usb'
    board = usb/'board/physical'
    tiny = sdk/'third_party/tinyusb/src'
    phy = sdk/'middleware/tinyusb/physical'
    echo = sdk/'examples/usb_echo'
    trace = sdk/'services/trace'
    inc = [phy/'include', echo, board/'include', usb/'board/include', usb/'fotg210/include',
           sdk/'core/include', trace/'include', active.YL/'module']
    src = [LAB/'platform/hosted_f2/entry.c', HERE/'report.c', HERE/'board_adapter.c',
           CDC/'app/runtime.c', HERE.parent/'usb_gate/gate.c', board/'m1_usb_physical.c',
           usb/'fotg210/src/dcd_fotg210.c', phy/'m1_cdc.c', phy/'descriptors.c',
           echo/'usb_echo.c', trace/'src/trace.c']
    extra=[]
    if application:
        src.remove(echo/'usb_echo.c')
        inc.remove(echo)
        application(src,inc,extra)
    src += [tiny/name for name in ('tusb.c','common/tusb_fifo.c','device/usbd.c','class/cdc/cdc_device.c')]
    elf = out/'TEST.ELF'
    subprocess.run([os.getenv('ARM_GCC','arm-none-eabi-gcc'), '-mcpu=arm926ej-s','-marm','-mfloat-abi=soft',
        '-std=c11','-Os','-ffreestanding','-fno-builtin','-fno-tree-loop-distribute-patterns',
        '-ffunction-sections','-fdata-sections','-fno-common','-Wall','-Wextra','-Werror',
        *['-I'+str(x) for x in inc],'-isystem',tiny,'-DCDC_PHYSICAL_VID=0xfffe','-DCDC_PHYSICAL_PID=0x0cdc',
        '-DCDC_PHYSICAL_RUN_MS=120000u','-DCDC_GATE=1','-DHOSTED_DIAG','-DHOSTED_ACTIVE',f'-DLC_RUN_TAG={tag}u',
        *extra,*src,'-nostdlib','-static','-T',CDC/'app/module.ld','-Wl,--defsym,HOSTED_ACTIVE=1',
        '-Wl,--gc-sections,--build-id=none,--strip-all,--no-undefined','-Wl,-Map,TEST.map','-lgcc','-o',elf],cwd=out,check=True)
    blob=elf.read_bytes()
    loads=validate_elf(blob)
    print('RX/RW', loads,flush=True)
    return blob,loads


def main(application=None, folder='usb-sdk'):
    if not __debug__: raise RuntimeError('requires assertions')
    tag=secrets.randbits(32) or 1
    out=LAB/'out'/folder/f'{tag:08x}'
    out.mkdir(parents=True)
    print(out,flush=True)
    for key in ('TMP','TEMP','TMPDIR'): os.environ[key]=str(out)
    blob,loads=guest(out,tag,application=application)
    active.package(out,tag,blob)
    manifest=out/'MANIFEST.json'
    meta=json.loads(manifest.read_bytes())
    with zipfile.ZipFile(out/'active.zip','a') as z:
        for license_path in ('tinyusb/LICENSE','fatfs/LICENSE.txt'):
            z.write(active.SDK/'third_party'/license_path,'licenses/'+license_path)
    with zipfile.ZipFile(out/'active.zip') as z:
        assert z.testzip() is None and z.read('TEST.ELF')==blob
        assert hashlib.sha256(z.read('M1PLUS.BIN')).hexdigest()==meta['sha256']
    meta.update(backend='SDK-FOTG210',loads=loads,application=folder)
    manifest.write_text(json.dumps(meta,indent=2),encoding='utf8')
    print(len(meta['active_cases']),meta['negative_reports'])

if __name__=='__main__': main()

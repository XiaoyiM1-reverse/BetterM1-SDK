"""Build a direct 3.2-f2 Lab2D module. Default: no raw writes; one OEM report."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import secrets
import struct
from zipfile import ZipFile, ZipInfo

import build_lab as lab
from project_paths import SDK_ROOT
from tools.decode_lab2c_rtos import parse_tag

ROOT = lab.b.ROOT


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--tag', type=parse_tag)
    p.add_argument('--zip', action='store_true')
    p.add_argument('--bind-image', type=Path, help='offline FAT32 snapshot with fresh LCDBIND.BIN')
    p.add_argument('--marker', type=Path, help='original 2048-byte marker, required only with --bind-image')
    a = p.parse_args(argv)
    if bool(a.bind_image) != bool(a.marker):
        p.error('--bind-image and --marker must be paired')
    tag = a.tag or secrets.randbelow(0xffffffff)+1
    b = lab.b
    base = ROOT/'out/lab2d_storage'
    lab.out = base/f'{tag:08x}'
    try:
        lab.out.mkdir(parents=True)
    except FileExistsError:
        p.error('tag already exists; use a fresh tag')
    for key in ('TEMP','TMP','TMPDIR'):
        os.environ[key] = str(lab.out)
    meta = dict(firmware='3.2-f2', tag=f'0x{tag:08x}', mode='read', report='LCDSTOR.BIN')
    flags = [f'-DLC_RUN_TAG=0x{tag:08x}u']
    if a.bind_image:
        from tools.bind_lab2d_storage import bind
        meta.update(bind(a.bind_image,a.marker,lab.out))
        flags.append('-DD_WRITE')
    src, sd = ROOT/'src', SDK_ROOT/'bsp/sd'
    body, sym = lab.build('lab2d_storage', [src/'boot02_entry.S',src/'lab2d_storage.c',
        sd/'src/blockdev.c',sd/'src/sd_poll.c'], ['-I'+str(lab.out), '-I'+str(SDK_ROOT/'bsp/include'),
        '-I'+str(sd/'include'), '-T',str(b.LINKER_SCRIPT),'-fno-tree-loop-distribute-patterns',
        '-ffunction-sections','-Wl,--gc-sections',*flags], allow_system_instructions=True)
    size = len(body)+32
    if not (body and size%4==0 and size<=min(77488,b.PLUSMAX) and sym['_start']==b.ENTRY
            and b.ENTRY<=sym['task']<sym['state'] and sym['state']%32==0
            and b.ENTRY<=sym['yl_entry']<sym['__image_end']==b.BASE+size<=b.SAFE_BODY_END+1
            and ('blockdev_write' in sym)==bool(a.bind_image)):
        raise ValueError('bad module layout or write mode')
    words = [b.MAGIC,b.VERSION,size,b.CACHED_BASE,b.CACHED_ENTRY,0,b.FOR_F2,0]
    words[5] = (-sum(words)-sum(struct.unpack(f'<{len(body)//4}I',body)))&0xffffffff
    image = struct.pack('<8I',*words)+body
    digest = hashlib.sha256(image).hexdigest()
    meta.update(image_bytes=size,image_sha256=digest)
    files = {'M1PLUS.BIN':image, 'MANIFEST.json':(json.dumps(meta,indent=2)+'\n').encode()}
    for name,data in files.items():
        (lab.out/name).write_bytes(data)
    print(json.dumps(meta,indent=2),lab.out/'M1PLUS.BIN',sep='\n')
    if a.zip:
        package = base/f'YILoader-Lab2D-Storage-{meta["mode"]}-3.2-f2-{digest[:12]}.zip'
        files['decode_lab2d_storage.py'] = (ROOT/'tools/decode_lab2d_storage.py').read_bytes()
        with ZipFile(package,'x') as z:
            for name,data in files.items():
                z.writestr(ZipInfo(name),data)
        with ZipFile(package) as z:
            if z.testzip() or z.read('M1PLUS.BIN')!=image:
                raise ValueError('package verification failed')
        print(package)


if __name__=='__main__':
    main()

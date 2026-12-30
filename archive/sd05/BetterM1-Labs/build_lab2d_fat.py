"""Build and exercise the hosted read-only FatFs + isolated ELF experiment."""
import argparse, hashlib, json, os, secrets, struct, sys, zlib
from pathlib import Path
import build_lab as lab
from project_paths import SDK_ROOT as sdk, ROOT


def main():
    if not __debug__: raise SystemExit('model verification requires Python assertions')
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('elf', type=Path)
    args=p.parse_args()
    loader = sdk / 'middleware/elf'
    if not all((loader / name).is_file() for name in ('elf_loader.c', 'elf_loader.h')):
        p.error(f'{loader}: missing SDK ELF loader; configure arm-local and set '
                'YILOADER_SDK_HINT=out/arm-local/sdk-source.txt or set YILOADER_SDK')
    data=args.elf.read_bytes()
    if not 52<=len(data)<=65536 or data[:6]!=b'\x7fELF\x01\x01': p.error('expected small ELF32 LE')
    crc=zlib.crc32(data)
    tag=secrets.randbelow(0xffffffff)+1
    out=ROOT/'out/lab2d_fat'/f'{tag:08x}'
    out.mkdir(parents=True)
    lab.out=out
    for k in ('TMP','TEMP','TMPDIR'): os.environ[k]=str(out)
    src=ROOT/'src'; sd=sdk/'bsp/sd'; fat=sdk/'middleware/fatfs'; upstream=sdk/'third_party/fatfs/source'
    sources=[src/x for x in ('boot02_entry.S','lab2d_storage.c','lab2d_fat.c','lab2d_string.c')]
    sources += [sd/'src/blockdev.c', sd/'src/sd_poll.c',fat/'diskio.c',upstream/'ff.c',loader/'elf_loader.c']
    flags=['-I'+str(x) for x in (sdk/'bsp/include',sd/'include',fat/'include',upstream,loader)]
    flags += ['-T',str(ROOT/'linker/lab2d_fat.ld'),'-DD_FATFS','-DBETTERM1_FATFS_READONLY=1',
              f'-DLC_RUN_TAG={tag}u',f'-DD_ELF_SIZE={len(data)}u',f'-DD_ELF_CRC={crc}u',
              '-mno-unaligned-access','-ffunction-sections','-fdata-sections','-Wl,--gc-sections',
              '-Wl,--undefined=__aeabi_uidiv','-lgcc']
    body,sym=lab.build('lab2d_fat',sources,flags,allow_system_instructions=True)
    b=lab.b; size=len(body)+32
    assert sym['_start']==b.ENTRY and sym['__image_end']==b.BASE+size and size<=min(77488,b.PLUSMAX)
    assert not {'disk_write','f_write','yi_elf_load_and_run'} & sym.keys()
    assert all(0x415da000<=sym[x]<0x415da000+size for x in ('fs','isolated','file'))
    words=[b.MAGIC,b.VERSION,size,b.CACHED_BASE,b.CACHED_ENTRY,0,b.FOR_F2,0]
    words[5]=(-sum(words)-sum(struct.unpack(f'<{len(body)//4}I',body)))&0xffffffff
    module=struct.pack('<8I',*words)+body
    sys.path[:0]=[str(ROOT/'tools'),str(sdk/'tests/storage')]
    import make_fat32 as img
    from check_lab2d_storage import run
    from decode_lab2d_fat import decode
    import tempfile
    with tempfile.TemporaryDirectory(dir=out) as t:
        path=Path(t)/'test.img'
        img.create_image(path,data)
        with path.open('rb') as f:
            for case in ('normal','mbr','corrupt','missing','deny_lock','release'):
                first=8192 if case=='mbr' else 0
                def sector(lba):
                    if first and lba==0:
                        block=bytearray(512); block[450]=0x0c; block[510:]=b'\x55\xaa'
                        struct.pack_into('<II',block,454,first,img.SECTORS)
                        return bytes(block)
                    assert first<=lba<first+img.SECTORS
                    lba-=first
                    f.seek(lba*512); block=bytearray(f.read(512))
                    if first and lba in (0,6): struct.pack_into('<I',block,28,first)
                    if case=='corrupt' and lba==img.DATA+3: block[4]^=1
                    if case=='missing' and lba==img.DATA: block[32]=0
                    return bytes(block)
                report=run(module,sym,case if case in ('deny_lock','release') else 'normal',
                           read_sector=sector,capacity=first+img.SECTORS,fat=True)
                if case=='release':
                    assert not report
                    continue
                d=decode(report,tag,crc,len(data))
                print(case,d)
                assert d['result']==dict(normal=0,mbr=0,corrupt=5,missing=3,deny_lock=1)[case]
                assert d['passed']==(case in ('normal','mbr'))
    (out/'MAIN.ELF').write_bytes(data)
    (out/'MANIFEST.json').write_text(json.dumps(dict(tag=tag,crc=crc,size=len(data),
        sha256=hashlib.sha256(module).hexdigest()),indent=2))
    (out/'M1PLUS.BIN').write_bytes(module)
    print(out,size)

if __name__=='__main__': main()

"""Offline only: generate a new marker, or bind its exact location in a FAT32 copy.

Use create in an empty host directory. Copy that file under the same name to
an otherwise verified, dedicated test volume. Supply a regular offline image
of that volume to build_lab2d_storage.py --bind-image ... --marker ... .
Supports only one mirrored FAT32 partition or superfloppy, one root cluster,
and a single-cluster marker in its first directory sector. Keep that directory
sector unchanged after imaging (including timestamps). No physical device I/O.
"""
import argparse
import hashlib
import json
from pathlib import Path
import secrets
import struct


def require(ok, why):
    if not ok:
        raise ValueError(why)


def create(directory):
    out=directory/'LCDBIND.BIN'
    data=b'LCDBIND1'+secrets.token_bytes(504)+bytes(1024)+b'LCDBIND2'+secrets.token_bytes(504)
    with out.open('xb') as f:
        f.write(data)
    return out


def bind(image, marker, out):
    require(image.is_file() and marker.is_file() and marker.stat().st_size==2048,'regular files only')
    original=marker.read_bytes()
    require(original[:8]==b'LCDBIND1' and original[1536:1544]==b'LCDBIND2' and
            original[512:1536]==bytes(1024) and all(len(set(original[i:i+504]))>128 for i in (8,1544)),
            'not a fresh LCDBIND marker')
    capacity,tail=divmod(image.stat().st_size,512)
    require(not tail and 0<capacity<2**32,'image sector count')
    guards={}
    def u16(b,i): return struct.unpack_from('<H',b,i)[0]
    def u32(b,i): return struct.unpack_from('<I',b,i)[0]
    with image.open('rb') as f:
        def sector(at):
            require(0<=at<capacity,'sector outside image')
            if at not in guards:
                f.seek(at*512)
                guards[at]=f.read(512)
                require(len(guards[at])==512,'short image read')
            return guards[at]
        start,span=0,capacity
        b=sector(0)
        require(b[510:]==b'\x55\xaa','missing MBR/VBR signature')
        if u16(b,11)!=512 or b[0] not in (0xeb,0xe9):
            require(b[450] in (0x0b,0x0c) and not any(b[462:510]),'expected one MBR FAT32 partition')
            start,span=u32(b,454),u32(b,458)
            require(start and span and start+span<=capacity,'partition outside image')
            b=sector(start)
        require(b[510:]==b'\x55\xaa' and b[0] in (0xeb,0xe9) and u16(b,11)==512 and
                u32(b,28)==start and b[16]==2 and not any(b[17:21]+b[22:24]+b[40:44]),'bad FAT32 BPB')
        spc,reserved,size,flen,root=b[13],u16(b,14),u32(b,32),u32(b,36),u32(b,44)
        require(spc in (4,8,16,32,64,128) and reserved and flen and 0<size<=span,'bad geometry')
        data=start+reserved+2*flen
        clusters=(start+size-data)//spc
        require(65525<=clusters<=0x0fffffee and clusters+2<=128*flen,'invalid FAT32 cluster count')
        def single(c):
            require(2<=c<clusters+2,'invalid cluster')
            a,b=(sector(start+reserved+i*flen+c//128) for i in range(2))
            require(a==b and u32(a,(c%128)*4)&0x0fffffff>=0x0ffffff8,'non-terminal or divergent FAT chain')
            return data+(c-2)*spc
        directory=sector(single(root))
        entries=[]
        for i in range(0,512,32):
            e=directory[i:i+32]
            if not e[0]: break
            if e[:11]==b'LCDBIND BIN': entries.append(e)
        require(len(entries)==1,'expected LCDBIND.BIN in first root sector')
        e=entries[0]
        require(e[11] in (0,32) and u32(e,28)==2048,'bad marker attributes or length')
        cluster=(u16(e,20)<<16)|u16(e,26)
        require(cluster!=root,'root crosslink')
        first=single(cluster)
        require(first+3<1619904 or first>1619905,'RW5 protected')
        for i in range(4):
            require(sector(first+i)==original[i*512:i*512+512],'marker or payload changed')
        # The two writable sectors are checked independently under the lock.
        del guards[first+1],guards[first+2]
    header=[f'#define D_FIRST {first}u', f'#define D_CAPACITY {capacity}u',
            'static const struct { uint32_t lba; uint8_t data[512]; } guards[] = {']
    for lba,data in guards.items():
        header.append('{'+str(lba)+'u,{'+','.join(map(str,data))+'}},')
    (out/'lab2d_storage_binding.h').write_text('\n'.join(header+['};','']),encoding='ascii')
    (out/'guards.json').write_text(json.dumps({k:v.hex() for k,v in guards.items()}),encoding='ascii')
    return dict(mode='write',first=first,capacity=capacity,guards=len(guards),
                marker_sha256=hashlib.sha256(original).hexdigest())


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('directory',type=Path,help='existing offline host directory (exclusive creation)')
    print(create(p.parse_args().directory))

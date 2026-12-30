import json,struct,sys
from pathlib import Path

def decode(data,tag,crc,size):
    w=struct.unpack('<128I',data)
    if w[:2]!=(0x54414644,1) or sum(w)&0xffffffff or w[4]!=tag or w[16:18]!=(crc,size):
        raise ValueError('invalid DFAT report, checksum, tag or ELF binding')
    ok=(not any(w[i] for i in (2,3,10,18,22,24,26,28,31)) and w[19]==3 and w[25]==size
        and w[27]==w[29]==2 and 0<w[7]==w[8]==w[30]<=512)
    return dict(passed=ok,result=w[2],host_error=w[10],sectors=w[8],fat_type=w[19],
                cluster_sectors=w[20],root_entries_sampled=w[23],open_rc=w[24],size=w[25],
                elf_rc=w[26],segments=w[27],entry=w[28],verified=w[29],max_ticks=w[13])

if __name__=='__main__':
    m=json.loads(Path(sys.argv[2]).read_text())
    d=decode(Path(sys.argv[1]).read_bytes(),m['tag'],m['crc'],m['size'])
    print(json.dumps(d,indent=2));sys.exit(not d['passed'])

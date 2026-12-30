"""Validate a 512-byte LCDSTOR.BIN against its run manifest."""
import argparse
import json
from pathlib import Path
import struct


def decode(data, tag, first=None):
    if len(data)!=512:
        raise ValueError('expected exactly 512 bytes')
    w=struct.unpack('<128I',data)
    if w[:2]!=(0x52545344,1) or sum(w)&0xffffffff or not tag or w[4]!=tag:
        raise ValueError('bad storage magic, version, checksum, or tag')
    passed=not (w[2] or w[3] or w[10]) and w[5]>=64 and 0<w[6]<=65535
    passed &= w[7]==36+bool(first) and w[8]==113 and 0<w[13]<1200000
    rows=[]
    for i,n in enumerate((1,8,32,64)):
        count,ticks,digest,ok=w[16+4*i:20+4*i]
        passed &= count==n and ok==1 and 0<ticks<=((n+3)//4)*w[13]
        # Sum of window durations only. Excludes OEM scheduling between batches.
        rows.append(dict(sectors=count,counts=ticks,fnv1a=f'{digest:08x}',
                         counts_per_sector=round(ticks/count,2) if count and ok else None))
    seed=tag
    for actual in w[32:40]:
        seed=(1664525*seed+1013904223)&0xffffffff
        passed &= actual==seed>>26
    passed &= w[40:42]==(8,1) and sum(r['counts'] for r in rows)<w[9]<=w[13]*w[7]
    if first:
        passed &= (first>0 and first+4<=w[5] and (first+3<1619904 or first>1619905)
                   and w[48:50]==(first,2) and w[50]>=6 and w[51:55]==(1,2,1,2))
    else:
        passed &= not any(w[48:55])
    return dict(passed=passed,result=w[2],unsafe=w[3],tag=f'0x{tag:08x}',capacity=w[5],
                batches=w[7],read_sectors=w[8],window_counts=w[9],max_counts=w[13],
                io_error=w[10],last_lba=w[11],last_count=w[12],reads=rows,
                random_lba=w[32:40],matched=w[40],sync=w[41],binding=w[48],
                guards=w[50],attempted=w[51],written=w[52],write_sync=w[53],verified=w[54])


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('report',type=Path)
    p.add_argument('manifest',type=Path)
    a=p.parse_args()
    meta=json.loads(a.manifest.read_text(encoding='utf8'))
    if meta['mode'] not in ('read','write') or (meta['mode']=='write')!=bool(meta.get('first')):
        p.error('invalid mode or binding')
    report=decode(a.report.read_bytes(),int(meta['tag'],0),meta.get('first'))
    if meta.get('first') and report['capacity']!=meta['capacity']:
        report['passed']=False
    print(json.dumps(report,indent=2))
    raise SystemExit(0 if report['passed'] else 1)


if __name__=='__main__':
    main()

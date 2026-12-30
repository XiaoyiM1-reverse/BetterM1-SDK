"""Cross-repository test: generated sectors -> SDK -> YL bytes -> PC decoder."""
from pathlib import Path
import struct
import subprocess
import sys

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE.parent / 'card02'), str(HERE.parents[2] / 'YILink/src')]
import card02
from yilink.protocol import Decoder, encode

ENTRY, DATA, DONE = 0x70, 0x71, 0x72
SECTORS, BASE, EOC = 131072, 32 + 2 * 1024, 0x0fffffff


def seed():
    """Sparse changes to SDK virtual_sd's FAT32 format; skip every other cluster."""
    sectors = {}
    fat = bytearray(40 * 512)
    struct.pack_into('<4I', fat, 0, 0x0ffffff8, EOC, EOC, EOC)

    def entry(name, cluster, size=0, attr=0x10):
        return struct.pack('<11sB14xHI', name.ljust(11).encode('ascii'), attr, cluster, size)

    sectors[BASE] = entry('BETTERM1', 3)
    directory = entry('.', 3) + entry('..', 0)
    cluster = 4
    for size in card02.SIZES:
        data = card02.payload(size)
        directory += entry(card02.filename(size).replace('.', ''), cluster if size else 0, size, 0x20)
        for start in range(0, size, 512):
            sectors[BASE + cluster - 2] = data[start:start + 512]
            nxt = cluster + 2 if start + 512 < size else EOC
            struct.pack_into('<I', fat, 4 * cluster, nxt)
            cluster += 2
    sectors[BASE + 1] = directory
    for start in range(0, cluster * 4, 512):
        for base in (32, 1056):
            sectors[base + start // 512] = fat[start:start + 512]
    info = bytearray(512)
    struct.pack_into('<I', info, 0, 0x41615252)
    struct.pack_into('<4I', info, 484, 0x61417272, SECTORS - BASE - cluster // 2, 5, 0)
    struct.pack_into('<I', info, 508, 0xaa550000)
    sectors[1] = sectors[7] = info
    return b''.join(struct.pack('<I512s', lba, sector) for lba, sector in sectors.items())


def frames(wire):
    decoder = Decoder()
    consumed = seq = 0
    for off in range(0, len(wire), 97):
        for kind, number, payload in decoder.feed(wire[off:off+97]):
            if number != seq:
                raise ValueError('sequence')
            consumed += 12 + len(payload)
            seq += 1
            yield kind, payload
    if consumed != len(wire):
        raise ValueError('trailing or skipped bytes')


def verify(wire):
    it = frames(wire)
    for size in card02.SIZES:
        for n in card02.SIZES:
            expected = struct.pack('<IB', n, 0) + card02.filename(n).encode('ascii')
            if next(it, None) != (ENTRY, expected):
                raise ValueError('directory')
        data = bytearray()
        while len(data) < size:
            kind, p = next(it, (None, b''))
            if kind != DATA or not 4 < len(p) <= 128 or p[:4] != struct.pack('<I', len(data)):
                raise ValueError('offset or chunk')
            data.extend(p[4:])
        end = struct.pack('<QQIIII', SECTORS*512, (SECTORS-BASE)*512, 512, len(card02.SIZES), size, size)
        if next(it, None) != (DONE, end) or data != card02.payload(size):
            raise ValueError('missing commit, wrong geometry or data')
    if next(it, None) is not None:
        raise ValueError('extra frame')


def main():
    if card02.manifest() != (card02.HERE / 'manifest.txt').read_text('ascii'):
        raise ValueError('CARD02 manifest')
    wire = subprocess.run([sys.argv[1]], input=seed(), stdout=subprocess.PIPE,
                          timeout=45, check=True).stdout
    verify(wire)
    first = next((seq, p) for seq, (kind, p) in enumerate(frames(wire)) if kind == DATA)
    seq, p = first
    bad_offset = wire.replace(encode(DATA, seq, p), encode(DATA, seq, b'\x01' + p[1:]), 1)
    for bad in (bad_offset, wire[:-44], wire[:-1] + bytes([wire[-1] ^ 1]), wire + b'!'):
        try:
            verify(bad)
        except ValueError:
            continue
        raise AssertionError('accepted malformed stream')
    print(f'CARD03: {len(card02.SIZES)} files, {sum(card02.SIZES)} bytes, '
          f'{sum(1 for _ in frames(wire))} frames; zero verification writes/syncs; M1 BLOCKED')


if __name__ == '__main__':
    main()

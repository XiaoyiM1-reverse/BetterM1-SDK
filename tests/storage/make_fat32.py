"""Build a deterministic FAT32 superfloppy without FatFs or host mount tools."""

import argparse
from pathlib import Path
from struct import pack_into


SECTOR = 512
RESERVED = 32
CLUSTERS = 65536  # Above the FAT16/FAT32 cluster-count boundary.
FAT_SECTORS = ((CLUSTERS + 2) * 4 + SECTOR - 1) // SECTOR
DATA = RESERVED + 2 * FAT_SECTORS
SECTORS = DATA + CLUSTERS
FRAGMENT_CHAIN = (3, 257, 4, 513)
FRAGMENT = bytes((i * 37 + (i >> 8) + 11) & 255 for i in range(1703))


def boot_sector():
    buf = bytearray(SECTOR)
    buf[:11] = b"\xeb\x58\x90MSWIN4.1"
    pack_into("<HBHBHHBHHHII", buf, 11, SECTOR, 1, RESERVED, 2, 0, 0,
              0xF8, 0, 63, 255, 0, SECTORS)
    pack_into("<IHHIHH", buf, 36, FAT_SECTORS, 0, 0, 2, 1, 6)
    pack_into("<BBBI11s8s", buf, 64, 0x80, 0, 0x29, 0x424D3101,
              b"NO NAME    ", b"FAT32   ")
    buf[510:] = b"\x55\xaa"
    return buf


def create_image(path, main=None):
    """Create a new image; main is optional raw ELF bytes, not a path."""
    files = [(b"FRAG    BIN", FRAGMENT_CHAIN, FRAGMENT)]
    if main is not None:
        needed = (len(main) + SECTOR - 1) // SECTOR
        if needed > CLUSTERS - 1 - len(FRAGMENT_CHAIN):
            raise ValueError("MAIN.ELF exceeds image capacity")
        available = (c for c in range(5, CLUSTERS + 2) if c not in FRAGMENT_CHAIN)
        files.append((b"MAIN    ELF", [next(available) for _ in range(needed)], main))

    fat = bytearray(FAT_SECTORS * SECTOR)
    eoc = 0x0FFFFFFF
    pack_into("<III", fat, 0, 0x0FFFFFF8, eoc, eoc)  # media, reserved, root
    root = bytearray(SECTOR)
    free = CLUSTERS - 1
    with Path(path).open("xb") as image:
        image.truncate(SECTORS * SECTOR)

        def put(sector, data):
            image.seek(sector * SECTOR)
            image.write(data)

        for index, (name, chain, contents) in enumerate(files):
            first = chain[0] if chain else 0
            entry = 32 * index
            pack_into("<11sB", root, entry, name, 0x20)
            pack_into("<HHHHI", root, entry + 20, first >> 16, 0, 0x5821,
                      first & 0xFFFF, len(contents))  # modified 2024-01-01
            free -= len(chain)
            for i, cluster in enumerate(chain):
                successor = chain[i + 1] if i + 1 < len(chain) else eoc
                pack_into("<I", fat, 4 * cluster, successor)
                put(DATA + cluster - 2, contents[i * SECTOR:(i + 1) * SECTOR])
        put(DATA, root)
        put(RESERVED, fat)
        put(RESERVED + FAT_SECTORS, fat)
        info = bytearray(SECTOR)
        pack_into("<I", info, 0, 0x41615252)
        pack_into("<III", info, 484, 0x61417272, free, 0xFFFFFFFF)
        pack_into("<I", info, 508, 0xAA550000)
        for start in (0, 6):
            put(start, boot_sector())
            put(start + 1, info)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path, help="new image path")
    parser.add_argument("--main", type=Path, help="copy into /MAIN.ELF")
    args = parser.parse_args()
    create_image(args.output, args.main.read_bytes() if args.main else None)

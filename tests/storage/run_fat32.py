"""Exercise the C driver in a private image and inspect the resulting FATs."""

from pathlib import Path
from struct import unpack_from
import subprocess
import sys
from tempfile import TemporaryDirectory

import make_fat32 as fixture


def verify(path, expected):
    with path.open("rb") as image:
        def sectors(lba, count=1):
            image.seek(lba * 512)
            data = image.read(count * 512)
            if len(data) != count * 512:
                raise ValueError(f"truncated sector {lba}")
            return data

        boot = sectors(0)
        reserved = unpack_from("<H", boot, 14)[0]
        size = unpack_from("<I", boot, 36)[0]
        fat = sectors(reserved, size)
        if fat != sectors(reserved + size, size):
            raise ValueError("FAT copies diverged")
        start = reserved + size * 2
        root = sectors(start)
        allocated = {2}
        for offset in range(0, 512, 32):
            name = root[offset:offset + 11]
            if name not in expected:
                continue
            high, _, _, low, length = unpack_from("<HHHHI", root, offset + 20)
            cluster = high << 16 | low
            data = bytearray()
            while cluster < 0x0FFFFFF8:
                if cluster < 2 or cluster in allocated:
                    raise ValueError(f"invalid/shared cluster {cluster}")
                allocated.add(cluster)
                data.extend(sectors(start + cluster - 2))
                cluster = unpack_from("<I", fat, cluster * 4)[0] & 0x0FFFFFFF
            if len(data) != (length + 511) // 512 * 512 or data[:length] != expected.pop(name):
                raise ValueError(f"wrong length or content for {name!r}")
        if expected:
            raise ValueError(f"missing files: {list(expected)}")


if __name__ == "__main__":
    with TemporaryDirectory(dir=".") as directory:
        disk = Path(directory) / "card.img"
        main = b"\x7fELF" + bytes(range(256)) * 5  # opaque payload, not executable
        fixture.create_image(disk, main)
        subprocess.run([str(Path(sys.argv[1]).resolve()), disk.name], cwd=directory, check=True)
        expected = {b"FRAG    BIN": fixture.FRAGMENT, b"MAIN    ELF": main}
        if "--readonly" not in sys.argv:
            expected[b"RESULT  BIN"] = bytes((i * 13 + (i >> 9)) & 255 for i in range(2229))
        verify(disk, expected)

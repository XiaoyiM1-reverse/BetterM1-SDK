"""Check the final offline model, independently of section names and locale."""
from pathlib import Path
import struct
import sys


def check(image):
    ident, kind, machine, version, entry, phoff = struct.unpack_from('<16sHHIII', image)
    assert ident[:7] == b'\x7fELF\x01\x01\x01'
    assert (kind, machine, version, entry) == (2, 40, 1, 0)
    assert struct.unpack_from('<HH', image, 42) == (32, 2)
    end = 0
    for i, permissions in enumerate((5, 6)):
        segment = struct.unpack_from('<8I', image, phoff + 32 * i)
        kind, offset, addr, phys, size, memory, flags, align = segment
        assert kind == 1 and flags == permissions
        assert end <= addr == phys and addr + memory <= 0x100000
        assert align > 0 and not (align & (align - 1)) and (offset - addr) % align == 0
        assert 0 < size <= memory and offset + size <= len(image)
        data = image[offset:offset + size]
        if i == 0:
            assert addr == entry and size > 0x2000
            assert struct.unpack_from('<I', data)[0] == 0xea0007fe  # b 0x2000
            assert b'BetterM1 offline v1\0' in data
        else:
            assert data.startswith(struct.pack('<I', 0x314d4244))
            assert memory - size > 4096  # BSS plus stack
        end = addr + memory
    print(f'Offline ARM ELF: {len(image)} bytes, model end {end:#x}')


if __name__ == '__main__':
    check(Path(sys.argv[1]).read_bytes())

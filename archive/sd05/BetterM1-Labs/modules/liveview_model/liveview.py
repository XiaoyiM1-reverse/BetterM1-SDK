"""Photo/LCD plane 0: synthetic packed-frame offsets, never device access."""

WIDTH, HEIGHT = 720, 480
ROW_BYTES = WIDTH * 2
FRAME_BYTES = ROW_BYTES * HEIGHT
SLOT_STEP = 0x007EA000
STARTS = tuple(0x035A1000 + i * SLOT_STEP for i in range(4))
CPU_BASE = 0x40000000
TABLE_SIZE = 21


def candidate(raw_index: int) -> int | None:
    """Return a reference slot only for modeled indices of a u32 sample."""
    if type(raw_index) is not int or not 0 <= raw_index <= 0xFFFFFFFF:
        raise ValueError('expected a u32 sample')
    index = raw_index & 0x1F
    if index >= TABLE_SIZE or index >= len(STARTS):
        return None
    return index


def span(slot: int, offset: int, size: int) -> tuple[int, int]:
    """Nonempty [P, end) in one tight frame. Slot is decoded, not raw."""
    if any(type(x) is not int for x in (slot, offset, size)):
        raise ValueError('integer slot, offset and size required')
    if not 0 <= slot < len(STARTS):
        raise ValueError('unknown slot')
    if offset < 0 or size <= 0 or size > FRAME_BYTES - offset:
        raise ValueError('outside packed frame')
    start = STARTS[slot] + offset
    return start, start + size

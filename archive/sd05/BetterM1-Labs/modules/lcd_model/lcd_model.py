"""Host-only arithmetic and ownership model for the M1 LCD/OSD spec."""

from dataclasses import dataclass
from enum import Enum, auto


WIDTH, HEIGHT = 720, 480
OSD_COPY_BYTES = 0x64800
OSD_WORK_D = (0x03218000, 0x0327C800, 0x032E1000, 0x03345800)
OSD_DISPLAY_D = (0x02EF4000, 0x02FBD000, 0x03086000, 0x0314F000)
OSD_ADDRESS_MATCH_H = (5, 4, 1, 2)  # Address cross-reference, not routing.
PLAYBACK_D = (0x035A1000, 0x04573000)
LIVE_D = (0x035A1000, 0x03D8B000, 0x04575000, 0x04D5F000)
LIVE_STRIDE = 0x7EA000
IMAGE_3_D = 0x05545000
IMAGE_BYTES = WIDTH * HEIGHT * 2
DRAM_LIMIT = 0x20000000  # Alias encoding aperture, not allocator capacity.


class Space(Enum):
    OFFSET = auto()
    WORD = auto()
    CPU_UNCACHED = auto()
    CPU_CACHED = auto()


@dataclass(frozen=True)
class Span:
    """Canonical half-open physical byte interval, with a nonempty length."""

    start: int
    end: int

    def __post_init__(self):
        if not 0 <= self.start < self.end <= DRAM_LIMIT:
            raise ValueError("interval outside DRAM encoding aperture")

    @classmethod
    def from_address(cls, address: int, size: int, space: Space):
        if not 0 <= address <= 0xFFFFFFFF or size <= 0:
            raise ValueError("invalid unsigned address or length")
        offset = {
            Space.OFFSET: lambda: address,
            Space.WORD: lambda: address * 4,
            Space.CPU_UNCACHED: lambda: address - 0x40000000,
            Space.CPU_CACHED: lambda: address - 0xC0000000,
        }[space]()
        return cls(offset, offset + size)

    def word_address(self) -> int:
        if self.start % 4:
            raise ValueError("unaligned display byte offset")
        return self.start // 4

    def overlaps(self, other: "Span") -> bool:
        return max(self.start, other.start) < min(self.end, other.end)


DISPLAY_EXCLUSIONS = (
    Span(0x02EF4000, 0x03540000),
    Span(LIVE_D[0], 0x0554A000),  # Conservative upper bound, not measured.
    *(Span(d, d + IMAGE_BYTES) for d in (*PLAYBACK_D, IMAGE_3_D)),
)


def validate_fixture_allocations(*surfaces: Span) -> None:
    """Screen known conflicts; passing does not establish available memory."""
    for i, surface in enumerate(surfaces):
        surface.word_address()
        if any(surface.overlaps(other) for other in (*DISPLAY_EXCLUSIONS, *surfaces[:i])):
            raise ValueError("overlapping display allocation")


class PixelFormat(Enum):
    INDEX8 = auto()
    YUV422 = auto()


@dataclass(frozen=True)
class Layout:
    fmt: PixelFormat
    pitch: int  # bytes, not pixels or words
    rows: int
    x: int
    y: int
    width: int
    height: int

    def __post_init__(self):
        if not isinstance(self.fmt, PixelFormat):
            raise ValueError("unknown pixel format")
        if self.pitch <= 0 or self.pitch % 4 or self.rows <= 0:
            raise ValueError("invalid word pitch or row count")
        if min(self.x, self.y) < 0 or min(self.width, self.height) <= 0:
            raise ValueError("invalid source rectangle")
        right = self.x + self.width
        row_end = right if self.fmt is PixelFormat.INDEX8 else ((right + 1) // 2) * 4
        if row_end > self.pitch or self.y + self.height > self.rows:
            raise ValueError("source rectangle exceeds backing layout")

    @property
    def byte_count(self) -> int:
        return self.pitch * self.rows

    @property
    def pitch_words(self) -> int:
        return self.pitch // 4

    def pixel_offset(self, x: int, y: int) -> int:
        """Index-byte offset for INDEX8; pair-base offset for YUV422."""
        if not (0 <= x < self.width and 0 <= y < self.height):
            raise ValueError("pixel outside source rectangle")
        column = self.x + x
        within_row = column if self.fmt is PixelFormat.INDEX8 else 4 * (column // 2)
        return (self.y + y) * self.pitch + within_row

    def read_yuv(self, data: bytes, x: int, y: int) -> tuple[int, int, int]:
        if self.fmt is not PixelFormat.YUV422 or len(data) < self.byte_count:
            raise ValueError("not a complete YUV422 surface")
        i = self.pixel_offset(x, y)
        return data[i + 2 * ((self.x + x) % 2)], data[i + 1], data[i + 3]


def playback_geometry(layout: Layout, out_width: int, out_height: int,
                      out_x: int, out_y: int) -> tuple[int, int, int, int, int]:
    """P image-path constraints and documented source/output encodings only."""
    if layout.fmt is not PixelFormat.YUV422:
        raise ValueError("not the image path")
    if not (0 < out_width <= 0x10000 and 0 < out_height <= 0xFFFE
            and 0 <= out_x <= 0xFFFF and 0 <= out_y <= 0xFFFF):
        raise ValueError("invalid output field")
    if layout.pitch // 2 >= 8192 or layout.y + layout.height >= 4096:
        raise ValueError("P image-path line or height limit")
    if layout.width > 4 * out_width:
        raise ValueError("P image-path width ratio limit")
    return (layout.pitch_words, layout.x << 10, layout.y << 10,
            (out_x << 16) | (out_width - 1), (out_y << 16) | (out_height + 1))


def scan_totals(timing_word: int) -> tuple[int, int]:
    """Decode total clocks per line and total lines; not the active rectangle."""
    if not 0 <= timing_word <= 0xFFFFFFFF:
        raise ValueError("invalid timing word")
    return (timing_word & 0xFFFF) + 1, (timing_word >> 16) + 1


def playback_address_fields(previous: tuple[int, int, int, int], buffer_index: int,
                            *, address_only: bool) -> tuple[int, int, int, int]:
    """P trace comparison: fields written in the two software paths."""
    if buffer_index not in (0, 1) or len(previous) != 4:
        raise ValueError("invalid P playback selection or field count")
    word = PLAYBACK_D[buffer_index] // 4
    return (word, word, *previous[2:]) if address_only else (word,) * 4


def copy_osd(work: bytes | memoryview, display: memoryview, *,
             work_span: Span, display_span: Span, slot: int) -> None:
    """G fixed-count copy over host arrays only; validate before mutation."""
    if not 0 <= slot < len(OSD_DISPLAY_D):
        raise ValueError("invalid display slot")
    if display_span.start != OSD_DISPLAY_D[slot]:
        raise ValueError("destination does not match G display slot")
    if min(len(work), len(display), work_span.end - work_span.start,
           display_span.end - display_span.start) < OSD_COPY_BYTES:
        raise ValueError("short OSD copy allocation")
    work_span.word_address()
    display_span.word_address()
    if work_span.overlaps(display_span):
        raise ValueError("aliased OSD copy allocations overlap")
    if display.readonly:
        raise ValueError("read-only OSD display fixture")
    display[:OSD_COPY_BYTES] = work[:OSD_COPY_BYTES]


def rect_index(color: int) -> int:
    return (color + 0x14) & 0xFF


def composite_osd(layout: Layout, planes: dict[int, tuple[bytes, tuple]],
                  background: tuple[int, int, int]) -> bytes:
    """G layer order and integer alpha over opaque RGB with synthetic tables."""
    if layout.fmt is not PixelFormat.INDEX8 or set(planes) - {1, 2, 3, 4}:
        raise ValueError("invalid OSD format or logical layer")
    for data, table in planes.values():
        if len(data) < layout.byte_count or len(table) != 256:
            raise ValueError("short index plane or invalid palette size")
        if any(len(entry) != 4 or any(not 0 <= c <= 255 for c in entry) for entry in table):
            raise ValueError("invalid RGBA table entry")
    if len(background) != 3 or any(not 0 <= c <= 255 for c in background):
        raise ValueError("invalid RGB background")
    rgb = bytearray(bytes(background) * (layout.width * layout.height))
    for p in (4, 3, 2, 1):
        if p not in planes:
            continue
        data, table = planes[p]
        for y in range(layout.height):
            row = layout.pixel_offset(0, y)
            for x in range(layout.width):
                r, g, b, a = table[data[row + x]]
                i = (y * layout.width + x) * 3
                if a == 255:
                    rgb[i:i + 3] = bytes((r, g, b))
                elif a:
                    for k, c in enumerate((r, g, b)):
                        rgb[i + k] = (rgb[i + k] * (255 - a) + c * a) // 255
    return bytes(rgb)


class Exchange:
    """Synthetic two-surface protocol; events are not inferred from registers."""

    def __init__(self, shown: Span, spare: Span):
        validate_fixture_allocations(shown, spare)
        self._shown, self._spare = shown, spare
        self._pending: Span | None = None
        self._retiring: Span | None = None
        self._epoch = 0
        self._phase = "idle"

    @property
    def shown(self) -> Span:
        return self._shown

    @property
    def writable(self) -> Span | None:
        return self._spare if self._phase in ("idle", "drawing") else None

    @property
    def quarantined(self) -> bool:
        return self._phase == "quarantined"

    def begin(self) -> tuple[int, Span]:
        if self._phase != "idle":
            raise ValueError("exchange already active")
        self._epoch += 1
        self._phase = "drawing"
        return self._epoch, self._spare

    def _expect(self, epoch: int, phase: str) -> None:
        if epoch != self._epoch or self._phase != phase:
            raise ValueError("stale epoch or out-of-order event")

    def write_complete(self, epoch: int) -> None:
        self._expect(epoch, "drawing")
        self._phase = "ready"

    def submit(self, epoch: int) -> None:
        self._expect(epoch, "ready")
        self._pending = self._spare
        self._phase = "pending"

    def accepted(self, epoch: int) -> None:
        self._expect(epoch, "pending")
        assert self._pending is not None
        self._retiring, self._shown = self._shown, self._pending
        self._pending = None
        self._phase = "retiring"

    def retired(self, epoch: int) -> None:
        self._expect(epoch, "retiring")
        assert self._retiring is not None
        self._spare, self._retiring = self._retiring, None
        self._phase = "idle"

    def timeout(self, epoch: int) -> None:
        if epoch != self._epoch or self._phase not in ("pending", "retiring"):
            raise ValueError("stale epoch or no submitted exchange")
        self._phase = "quarantined"

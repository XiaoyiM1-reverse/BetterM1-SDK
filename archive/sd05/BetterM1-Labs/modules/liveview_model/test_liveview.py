"""Independent expected values from the 3.2-cn reference layout."""

import unittest

from liveview import (CPU_BASE, FRAME_BYTES, ROW_BYTES, SLOT_STEP, STARTS,
                      TABLE_SIZE, candidate, span)


class PhotoLCDModel(unittest.TestCase):
    def test_address_units_and_exclusive_ends(self):
        expected = (
            (0x035A1000, 0x00D68400, 0x435A1000, 0x03649C00),
            (0x03D8B000, 0x00F62C00, 0x43D8B000, 0x03E33C00),
            (0x04575000, 0x0115D400, 0x44575000, 0x0461DC00),
            (0x04D5F000, 0x01357C00, 0x44D5F000, 0x04E07C00),
        )
        self.assertEqual(len(STARTS), 4)
        for slot, row in enumerate(expected):
            p, end = span(slot, 0, FRAME_BYTES)
            self.assertEqual((p, p >> 2, CPU_BASE + p, end), row)
            self.assertEqual(span(slot, FRAME_BYTES - 1, 1), (end - 1, end))

    def test_index_domain(self):
        self.assertEqual(TABLE_SIZE, 21)
        for high in (0, 0xFFFFFFE0):
            for index in range(32):
                with self.subTest(high=high, index=index):
                    self.assertEqual(candidate(high | index), index if index < 4 else None)
        for invalid in (-1, 1 << 32, None, True):
            with self.assertRaises(ValueError):
                candidate(invalid)

    def test_unknown_slots_do_not_alias(self):
        for slot in (None, -1, 4, 7, 20, 21, 31, 32, False):
            with self.assertRaises(ValueError):
                span(slot, 0, 1)

    def test_packed_rows_and_crop(self):
        self.assertEqual(ROW_BYTES, 360 * 4)
        self.assertEqual(FRAME_BYTES, 256 * 2700)
        self.assertEqual(span(0, 479 * ROW_BYTES, ROW_BYTES), (0x03649660, 0x03649C00))
        # 16:9 uses source rows [60,420), not 405 output rows.
        a, b = span(0, 60 * ROW_BYTES, 360 * ROW_BYTES)
        self.assertEqual((a - STARTS[0], b - STARTS[0]), (86400, 604800))

    def test_invalid_spans(self):
        for offset, size in ((-1, 1), (0, 0), (0, -1), (0, SLOT_STEP),
                             (FRAME_BYTES, 1), (FRAME_BYTES - 1, 2),
                             (0, FRAME_BYTES + 1), (0xFFFFFFFF, 2), (0, 1.5)):
            with self.subTest(offset=offset, size=size), self.assertRaises(ValueError):
                span(3, offset, size)

    def test_gaps_and_still_workspace(self):
        for slot in range(3):
            self.assertEqual(STARTS[slot + 1] - STARTS[slot], 0x007EA000)
            self.assertLess(span(slot, 0, FRAME_BYTES)[1], STARTS[slot + 1])
        self.assertLess(span(2, 0, FRAME_BYTES)[1], 0x04625800)
        self.assertLess(0x04625800, STARTS[3])
        upstream = STARTS[3] + SLOT_STEP
        self.assertEqual(upstream, 0x05549000)
        self.assertEqual(0x0554A000 - upstream, 0x1000)


if __name__ == '__main__':
    unittest.main(verbosity=2)

import unittest

from lcd_model import (
    DISPLAY_EXCLUSIONS, DRAM_LIMIT, HEIGHT, IMAGE_3_D, IMAGE_BYTES, LIVE_D,
    LIVE_STRIDE, OSD_ADDRESS_MATCH_H, OSD_COPY_BYTES, OSD_DISPLAY_D, OSD_WORK_D,
    PLAYBACK_D, WIDTH, Exchange, Layout, PixelFormat, Space, Span, composite_osd,
    copy_osd, playback_address_fields, playback_geometry, rect_index, scan_totals,
    validate_fixture_allocations,
)


class AddressTests(unittest.TestCase):
    def test_observed_osd_mapping(self):
        self.assertEqual(OSD_ADDRESS_MATCH_H, (5, 4, 1, 2))
        self.assertEqual(len(OSD_WORK_D), 4)
        self.assertEqual(len(OSD_DISPLAY_D), 4)
        for work, disp, cpu, word in zip(
            OSD_WORK_D, OSD_DISPLAY_D,
            (0x43218000, 0x4327C800, 0x432E1000, 0x43345800),
            (0x00BBD000, 0x00BEF400, 0x00C21800, 0x00C53C00),
        ):
            self.assertEqual(work, Span.from_address(cpu, OSD_COPY_BYTES, Space.CPU_UNCACHED).start)
            self.assertEqual(disp, Span.from_address(word, OSD_COPY_BYTES, Space.WORD).start)
        self.assertEqual([b - a for a, b in zip(OSD_WORK_D, OSD_WORK_D[1:])], [0x64800] * 3)
        self.assertEqual([b - a for a, b in zip(OSD_DISPLAY_D, OSD_DISPLAY_D[1:])], [0xC9000] * 3)

    def test_alias_overlap_and_exact_touch(self):
        uncached = Span.from_address(0x40100000, 64, Space.CPU_UNCACHED)
        cached = Span.from_address(0xC0100020, 64, Space.CPU_CACHED)
        word = Span.from_address(0x00040010, 64, Space.WORD)
        self.assertTrue(uncached.overlaps(cached))
        self.assertFalse(uncached.overlaps(word))
        self.assertEqual(cached.word_address(), 0x40008)
        with self.assertRaisesRegex(ValueError, "overlap"):
            validate_fixture_allocations(uncached, cached)
        validate_fixture_allocations(uncached, word)

    def test_excluded_spans(self):
        self.assertEqual(DISPLAY_EXCLUSIONS[0], Span(0x02EF4000, 0x03540000))
        self.assertEqual(DISPLAY_EXCLUSIONS[1], Span(0x035A1000, 0x0554A000))
        self.assertEqual([LIVE_D[0] + i * LIVE_STRIDE for i in range(4)], list(LIVE_D))
        self.assertEqual(LIVE_D[-1] + LIVE_STRIDE, 0x05549000)
        self.assertEqual(PLAYBACK_D[0], LIVE_D[0])
        self.assertEqual(LIVE_D[2] - PLAYBACK_D[1], 0x2000)
        self.assertEqual(LIVE_D[-1] + LIVE_STRIDE - IMAGE_3_D, 0x4000)
        self.assertEqual(DISPLAY_EXCLUSIONS[2:], (
            Span(0x035A1000, 0x03649C00), Span(0x04573000, 0x0461BC00),
            Span(0x05545000, 0x055EDC00),
        ))
        for address in (0xC2EF4000, 0x43218000, 0xC353FFFC, 0x45549000, 0x455EDBFC):
            space = Space.CPU_CACHED if address >= 0xC0000000 else Space.CPU_UNCACHED
            with self.subTest(address=hex(address)), self.assertRaisesRegex(ValueError, "overlap"):
                validate_fixture_allocations(Span.from_address(address, 4, space))

    def test_reject_wrap_wrong_alias_and_unaligned(self):
        for address, size, space in (
            (0xFFFFFFFF, 2, Space.CPU_CACHED),
            (0xDFFFFFFC, 5, Space.CPU_CACHED),
            (0x60000000, 1, Space.CPU_UNCACHED),
            (0x40000000, 4, Space.CPU_CACHED),
            (0x100000000, 4, Space.OFFSET),
            (0x08000000, 4, Space.WORD),
            (0, 0, Space.OFFSET),
            (-1, 1, Space.OFFSET),
        ):
            with self.subTest(address=address, space=space), self.assertRaises(ValueError):
                Span.from_address(address, size, space)
        self.assertEqual(Span.from_address(0xDFFFFFFC, 4, Space.CPU_CACHED).end, DRAM_LIMIT)
        with self.assertRaisesRegex(ValueError, "unaligned"):
            validate_fixture_allocations(Span(1, 5))


class LayoutTests(unittest.TestCase):
    def test_total_scan_timing_is_not_the_visible_rectangle(self):
        clocks, lines = scan_totals(0x020C0359)
        self.assertEqual((clocks, lines), (858, 525))
        self.assertNotEqual((clocks, lines), (WIDTH, HEIGHT))
        self.assertEqual(clocks * lines, 450450)

    def test_playback_register_geometry(self):
        image = Layout(PixelFormat.YUV422, 1440, 480, 0, 0, 720, 480)
        self.assertEqual(image.byte_count, 0xA8C00)
        self.assertEqual(image.byte_count, IMAGE_BYTES)
        self.assertEqual(playback_geometry(image, 720, 480, 26, 14), (0x168, 0, 0, 0x1A02CF, 0xE01E1))
        self.assertEqual(image.pixel_offset(719, 479), 0xA8BFC)
        strip = Layout(PixelFormat.YUV422, 4608, 481, 180, 1, 720, 480)
        self.assertEqual(playback_geometry(strip, 720, 480, 26, 14)[:3], (1152, 180 << 10, 1024))

    def test_yuv_pair_shares_chroma_not_luma(self):
        layout = Layout(PixelFormat.YUV422, 12, 2, 2, 1, 3, 1)
        data = bytes([0xAD] * 16 + [20, 128, 40, 129, 80, 90, 100, 110])
        self.assertEqual([layout.pixel_offset(x, 0) for x in range(3)], [16, 16, 20])
        self.assertEqual([layout.read_yuv(data, x, 0) for x in range(3)],
                         [(20, 128, 129), (40, 128, 129), (80, 90, 110)])
        black = Layout(PixelFormat.YUV422, 4, 1, 0, 0, 2, 1)
        fill = (0x80008000).to_bytes(4, "little")
        self.assertEqual([black.read_yuv(fill, x, 0) for x in range(2)], [(0, 128, 128)] * 2)

    def test_bad_pitch_window_and_image_path_limits(self):
        for fmt, pitch, rows, x, y, width, height in (
            (PixelFormat.INDEX8, 716, 480, 0, 0, 720, 480),
            (PixelFormat.INDEX8, 721, 480, 0, 0, 720, 480),
            (PixelFormat.INDEX8, 720, 480, 1, 0, 720, 480),
            (PixelFormat.INDEX8, 720, 480, 0, 1, 720, 480),
            (PixelFormat.YUV422, 1440, 480, 2, 0, 720, 480),
        ):
            with self.subTest(fmt=fmt, pitch=pitch, x=x, y=y), self.assertRaises(ValueError):
                Layout(fmt, pitch, rows, x, y, width, height)
        for image, out_w in (
            (Layout(PixelFormat.YUV422, 16384, 480, 0, 0, 720, 480), 720),
            (Layout(PixelFormat.YUV422, 1440, 4096, 0, 3616, 720, 480), 720),
            (Layout(PixelFormat.YUV422, 1440, 480, 0, 0, 720, 480), 179),
        ):
            with self.subTest(image=image, out_w=out_w), self.assertRaises(ValueError):
                playback_geometry(image, out_w, 480, 26, 14)


class OSDTests(unittest.TestCase):
    def test_full_v0_pattern_tight_and_padded(self):
        bg = (70, 90, 110)
        corners = ((255, 20, 0), (0, 255, 20), (20, 0, 255), (250, 250, 0))
        opaque = (80, 160, 200)
        odd_line = (40, 50, 60)
        border = (220, 220, 220)
        for pitch in (720, 736):
            with self.subTest(pitch=pitch):
                layout = Layout(PixelFormat.INDEX8, pitch, HEIGHT, 0, 0, WIDTH, HEIGHT)
                self.assertEqual(layout.pitch_words, pitch // 4)
                self.assertEqual(WIDTH * HEIGHT, 0x54600)
                self.assertEqual(OSD_COPY_BYTES - WIDTH * HEIGHT, 0x10200)
                default = [(255, 0, 255, 255)] * 256  # Padding poison is visible if read.
                bottom, top = default.copy(), default.copy()
                bottom[7], bottom[8] = (*opaque, 255), (*odd_line, 255)
                bottom[9] = (99, 88, 77, 0)
                top[7], top[8], top[9] = (81, 83, 85, 0), (*border, 255), (200, 60, 20, 128)
                for c, rgb in enumerate(corners):
                    top[10 + c] = (*rgb, 255)
                low = bytearray([255]) * layout.byte_count
                high = low.copy()
                for y in range(HEIGHT):
                    start = y * pitch
                    low[start:start + WIDTH] = bytes([7 + y % 2]) * WIDTH
                    high[start:start + WIDTH] = bytes([8 if y in (0, HEIGHT - 1) else 7]) * WIDTH
                    high[start], high[start + WIDTH - 1] = 8, 8
                for y in range(31, 35):
                    low[y * pitch + 10:y * pitch + 14] = bytes([9]) * 4  # Transparent hole.
                for y in range(40, 44):
                    high[y * pitch + 20:y * pitch + 25] = bytes([9]) * 5
                for c, i in enumerate((0, WIDTH - 1, (HEIGHT - 1) * pitch, (HEIGHT - 1) * pitch + WIDTH - 1)):
                    high[i] = 10 + c
                actual = composite_osd(layout, {1: (high, tuple(top)), 4: (low, tuple(bottom))}, bg)
                expected = bytearray()
                for y in range(HEIGHT):
                    for x in range(WIDTH):
                        if x in (0, WIDTH - 1) and y in (0, HEIGHT - 1):
                            color = corners[2 * (y > 0) + (x > 0)]
                        elif x in (0, WIDTH - 1) or y in (0, HEIGHT - 1):
                            color = border
                        elif 31 <= y < 35 and 10 <= x < 14:
                            color = bg
                        elif 40 <= y < 44 and 20 <= x < 25:
                            color = (140, 109, 109) if y % 2 == 0 else (120, 55, 39)
                        else:
                            color = odd_line if y % 2 else opaque
                        expected.extend(color)
                self.assertEqual(len(actual), 720 * 480 * 3)
                self.assertTrue(actual == expected, "full V0 RGB layout mismatch")

    def test_all_logical_layers_and_nonzero_window(self):
        layout = Layout(PixelFormat.INDEX8, 8, 3, 2, 1, 4, 1)
        planes = {}
        for p in (4, 3, 2, 1):
            alpha = 254 + (p != 1)
            pal = tuple([(0, 0, 0, 0), (25 * p, 6, 8, alpha)] + [(0, 0, 0, 255)] * 254)
            data = bytearray([255] * 24)
            data[10:14] = bytes([0] * (p - 1) + [1] * (5 - p))
            planes[p] = data, pal
        # Testing prefixes explicitly also isolates each middle layer's precedence.
        for p in (4, 3, 2):
            selected = {k: v for k, v in planes.items() if k >= p}
            self.assertEqual(composite_osd(layout, selected, (0, 0, 0))[-3:], bytes((25 * p, 6, 8)))
        self.assertEqual(composite_osd(layout, planes, (0, 0, 0)), bytes((24, 5, 7) + (25, 6, 8) * 3))
        self.assertEqual(rect_index(0), 0x14)
        self.assertEqual(rect_index(0xEC), 0)

    def test_fixed_copy_with_canaries(self):
        pattern = bytes(range(256)) * (OSD_COPY_BYTES // 256)
        src = b"HEAD" + pattern + b"TAIL"
        dst = bytearray(b"head" + bytes(OSD_COPY_BYTES) + b"tail")
        work = Span(OSD_WORK_D[0], OSD_WORK_D[0] + OSD_COPY_BYTES)
        display = Span(OSD_DISPLAY_D[0], OSD_DISPLAY_D[0] + OSD_COPY_BYTES)
        copy_osd(memoryview(src)[4:-4], memoryview(dst)[4:-4], work_span=work, display_span=display, slot=0)
        self.assertEqual(src, b"HEAD" + pattern + b"TAIL")
        self.assertEqual(dst, b"head" + pattern + b"tail")

    def test_invalid_copy_keeps_destination(self):
        work = Span(OSD_WORK_D[0], OSD_WORK_D[0] + OSD_COPY_BYTES)
        display = Span(OSD_DISPLAY_D[0], OSD_DISPLAY_D[0] + OSD_COPY_BYTES)
        alias = Span.from_address(0xC2EF4000, OSD_COPY_BYTES, Space.CPU_CACHED)
        src = bytes([0xFF]) * OSD_COPY_BYTES
        dst = bytearray(OSD_COPY_BYTES)
        for source, target, source_span, dest_span, slot in (
            (src, dst, work, display, -1), (src, dst, work, display, 4),
            (src, dst, work, display, 1), (src[:-1], dst, work, display, 0),
            (src, memoryview(dst)[:-1], work, display, 0),
            (src, dst, Span(work.start, work.end - 1), display, 0),
            (src, dst, work, Span(display.start, display.end - 1), 0),
            (src, bytes(dst), work, display, 0),
            (src, dst, alias, display, 0),
        ):
            with self.assertRaises(ValueError):
                copy_osd(source, memoryview(target), work_span=source_span, display_span=dest_span, slot=slot)
            self.assertFalse(any(dst))


class ExchangeTests(unittest.TestCase):
    def setUp(self):
        self.front = Span(0x100000, 0x100000 + IMAGE_BYTES)
        self.back = Span(0x200000, 0x200000 + IMAGE_BYTES)
        self.model = Exchange(self.front, self.back)

    def test_full_and_address_only_are_distinct_p_software_traces(self):
        previous = (0xD68400,) * 4
        self.assertEqual(playback_address_fields(previous, 1, address_only=False), (0x115CC00,) * 4)
        self.assertEqual(playback_address_fields(previous, 1, address_only=True), (0x115CC00,) * 2 + previous[2:])
        with self.assertRaises(ValueError):
            playback_address_fields(previous, 2, address_only=False)

    def test_produce_submit_accept_retire_and_repeat(self):
        for shown, spare in ((self.front, self.back), (self.back, self.front)):
            epoch, drawing = self.model.begin()
            self.assertEqual(drawing, spare)
            self.assertEqual(self.model.writable, spare)
            with self.assertRaises(ValueError):
                self.model.submit(epoch)
            self.model.write_complete(epoch)
            self.assertIsNone(self.model.writable)
            self.assertEqual(self.model.shown, shown)
            self.model.submit(epoch)
            with self.assertRaises(ValueError):
                self.model.accepted(epoch - 1)
            with self.assertRaises(ValueError):
                self.model.retired(epoch)
            self.assertIsNone(self.model.writable)
            self.assertEqual(self.model.shown, shown)
            self.model.accepted(epoch)
            self.assertEqual(self.model.shown, spare)
            self.assertIsNone(self.model.writable)
            with self.assertRaises(ValueError):
                self.model.accepted(epoch)
            with self.assertRaises(ValueError):
                self.model.retired(epoch - 1)
            with self.assertRaises(ValueError):
                self.model.begin()
            self.model.retired(epoch)
            self.assertEqual(self.model.writable, shown)
            with self.assertRaises(ValueError):
                self.model.retired(epoch)

    def test_timeout_before_and_after_acceptance_fail_closed(self):
        for accepted in (False, True):
            with self.subTest(accepted=accepted):
                model = Exchange(self.front, self.back)
                epoch, _ = model.begin()
                model.write_complete(epoch)
                model.submit(epoch)
                if accepted:
                    model.accepted(epoch)
                model.timeout(epoch)
                self.assertTrue(model.quarantined)
                self.assertEqual(model.shown, self.back if accepted else self.front)
                self.assertIsNone(model.writable)
                with self.assertRaises(ValueError):
                    model.begin()
                for event in (model.accepted, model.retired):
                    with self.assertRaises(ValueError):
                        event(epoch)


if __name__ == "__main__":
    unittest.main()

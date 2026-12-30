import io
import unittest

from receive import capture


class CaptureTest(unittest.TestCase):
    def test_preserves_binary_and_limit(self):
        source = io.BytesIO(b'\x00\r\n\xffextra')
        sink = io.BytesIO()
        self.assertEqual(capture(source, sink, chunk_size=3, limit=4), 4)
        self.assertEqual(sink.getvalue(), b'\x00\r\n\xff')
        self.assertEqual(source.read(), b'extra')

    def test_ignores_empty_timeout_read(self):
        class Source:
            def __init__(self):
                self.chunks = iter((b'', b'ab', b'', b'c'))

            def read(self, count):
                data = next(self.chunks)
                assert len(data) <= count
                return data

        sink = io.BytesIO()
        self.assertEqual(capture(Source(), sink, limit=3), 3)
        self.assertEqual(sink.getvalue(), b'abc')


if __name__ == '__main__':
    unittest.main()

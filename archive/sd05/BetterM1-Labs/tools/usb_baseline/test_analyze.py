import hashlib
import struct
import tempfile
import unittest
from pathlib import Path

from analyze import analyze, config_tree, read_markers, read_pcap, sense_code

DEVICE = bytes.fromhex('1201000200000040bd2d0100000101020301')
CONFIG = bytes.fromhex('09022000010100c0010904000002080650000705010200020007058202000200')
SENSE = bytes.fromhex('700002000000000a000000003a0000000000')
STALL = 0xc0000004


class Capture:
    def __init__(self):
        self.packets = []

    def packet(self, ep, p=b'', *, complete=False, irp=5, status=0, stage=None, original=None):
        h = b'' if stage is None else bytes([stage])
        header = struct.pack('<HQIHBHHBBI', 27 + len(h), irp, status, 0, complete, 4, 3, ep,
                             3 if stage is None else 2, len(p) if original is None else original)
        packet = header + h + p
        self.packets.append(struct.pack('<4I', 1767225600, 1000 * len(self.packets), len(packet),
                                        len(packet) if original is None else 27 + len(h) + original) + packet)
        return len(self.packets)

    def descriptors(self, device=DEVICE):
        for kind, data in [(1, device), (2, CONFIG[:9]), (2, CONFIG)]:
            self.packet(0x80, struct.pack('<BBHHH', 0x80, 6, kind << 8, 0, len(data)), stage=0)
            self.packet(0x80, data, complete=True, stage=3)

    def cbw(self, cdb, *, tag=9, lun=0, size=0):
        return self.packet(1, b'USBC' + struct.pack('<IIBBB', tag, size, 0x80 if size else 0, lun, len(cdb))
                           + cdb.ljust(16, b'\0'))

    def csw(self, status=0, *, tag=9, residue=0):
        return self.packet(0x82, b'USBS' + struct.pack('<IIB', tag, residue, status), complete=True)

    def write(self, path):
        path.write_bytes(bytes.fromhex('d4c3b2a102000400000000000000000000010000f9000000')
                         + b''.join(self.packets))


class OfflineTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.pcap = Path(self.tmp.name) / 'fixture.pcap'
        self.csv = self.pcap.with_suffix('.csv')

    def test_eject_stall_sense_tag_reuse_and_descriptor_boundary(self):
        c = Capture()
        c.descriptors()
        eject = c.cbw(bytes.fromhex('1b0000000200'))
        c.csw(tag=10)  # wrong tag is not accepted
        eject_csw = c.csw()
        query = c.cbw(bytes.fromhex('25000000000000000000'), size=8)
        c.packet(0x82, complete=True, status=STALL)
        c.csw(1)
        c.cbw(bytes.fromhex('030000001200'), size=18)
        sense = c.packet(0x82, SENSE, complete=True)
        c.csw()
        block = c.cbw(bytes.fromhex('28000000000000000100'), size=512)
        c.packet(0x82, b'\0' * 32, complete=True, original=512)
        c.csw()
        unfinished = c.cbw(bytes(6))
        c.packet(0x82, complete=True, status=0xc0000011)
        c.descriptors(DEVICE[:10] + bytes.fromhex('2e01') + DEVICE[12:])
        c.write(self.pcap)
        self.csv.write_text('time,action,note\n2026-01-01T08:00:00.007+08:00,eject,"manual, approx"\n',
                            encoding='utf-8-sig')
        r = analyze(self.pcap, self.csv)
        a, b = r['observations']
        self.assertEqual((a['vid_pid'], b['vid_pid']), ('2DBD:0001', '2DBD:012E'))
        self.assertEqual(a['configurations'][0]['bot_pair'], (1, 0x82))
        self.assertEqual(a['configurations'][0]['descriptor_hex'], b['configurations'][0]['descriptor_hex'])
        self.assertEqual(r['truncated'], 1)
        self.assertEqual(a['ejects'][0]['cbw']['frame'], eject)
        self.assertEqual(a['ejects'][0]['csw']['frame'], eject_csw)
        self.assertEqual(len(a['post_eject_no_medium']), 1)
        s = a['post_eject_no_medium'][0]
        self.assertEqual((s['failed_query']['cbw']['frame'], s['sense']['at']['frame']), (query, sense))
        self.assertEqual(a['incomplete_bot'][0]['cbw']['frame'], unfinished)
        self.assertEqual(a['first_block_command']['cbw']['frame'], block)
        self.assertEqual(a['observed_block_commands_after_eject'], 1)
        self.assertEqual(b['observed_block_commands_after_eject'], 0)
        m = r['markers'][0]
        self.assertEqual((m['prior_frame'], m['at_or_next_frame']), (7, 8))
        self.assertTrue(m['capture_range_contains_marker'])
        self.assertEqual(next(e['frame'] for e in m['nearby_observations'] if e['event'] == 'eject_csw'), eject_csw)

    def test_no_eject_with_wrong_lun_or_nonzero_scsi_status(self):
        c = Capture()
        c.descriptors()
        c.cbw(bytes.fromhex('1b0000000200'), lun=1)
        c.csw(1)
        c.cbw(bytes.fromhex('1b0000000200'), lun=2)
        c.csw()
        c.cbw(bytes(6), lun=1)
        c.csw(1)
        c.cbw(bytes.fromhex('030000001200'), size=18, lun=2)
        c.packet(0x82, SENSE, complete=True)
        c.csw()
        c.write(self.pcap)
        a = analyze(self.pcap)['observations'][0]
        self.assertEqual([e['lun'] for e in a['ejects']], [2])
        self.assertEqual(a['post_eject_no_medium'], [])

    def test_bad_container_and_invalid_csv(self):
        self.pcap.write_bytes(bytes.fromhex('0a0d0d0a'))
        with self.assertRaisesRegex(ValueError, 'PCAPNG'):
            list(read_pcap(self.pcap))
        c = Capture()
        c.descriptors()
        c.write(self.pcap)
        self.pcap.write_bytes(self.pcap.read_bytes()[:-1])
        with self.assertRaisesRegex(ValueError, 'incomplete PCAP record body'):
            list(read_pcap(self.pcap))
        self.csv.write_text('time,action,note\n2026-01-01T00:00:00,plug,\n', encoding='utf-8')
        with self.assertRaisesRegex(ValueError, 'explicit UTC offset'):
            read_markers(self.csv)

    def test_short_config_and_sense_are_not_evidence(self):
        self.assertIsNone(config_tree(CONFIG[:9]))
        self.assertIsNone(config_tree(CONFIG[:18] + b'\0' + CONFIG[19:]))
        self.assertIsNone(sense_code(SENSE[:13]))
        self.assertEqual(sense_code(bytes.fromhex('72023a0000000000')), '02/3A/00')

    def test_optional_legacy_capture(self):
        source = Path(__file__).resolve().parents[3] / 'M1-USB-baseline-20261229-141649.pcap'
        if not source.is_file():
            self.skipTest('local legacy PCAP not distributed')
        self.assertEqual(hashlib.sha256(source.read_bytes()).hexdigest(),
                         '892374e1ed6ab4e427d770cc9335c8d3eb39af40c72b3a0ed5eb192b30cff816')
        r = analyze(source)
        self.assertEqual((r['frames'], r['truncated'], r['markers']), (1780, 80, []))
        a, b = r['observations']
        self.assertEqual([(o['vid_pid'], o['device_descriptor']['frame'], o['configurations'][0]['response']['frame'])
                          for o in (a, b)], [('2DBD:0001', 2, 6), ('2DBD:012E', 926, 930)])
        self.assertEqual(a['configurations'][0]['descriptor_hex'], b['configurations'][0]['descriptor_hex'])
        self.assertEqual((a['ejects'][0]['cbw']['frame'], a['ejects'][0]['csw']['frame']), (589, 592))
        self.assertEqual(len(a['post_eject_no_medium']), 28)
        self.assertEqual(a['post_eject_no_medium'][0]['sense']['at']['frame'], 600)
        self.assertEqual(a['observed_block_commands_after_eject'], 0)
        self.assertEqual([x['cbw']['frame'] for x in a['incomplete_bot']], [921])
        self.assertIn((924, '0xC0000011'), [(x['at']['frame'], x['status']) for x in a['transport_errors']])
        self.assertEqual(b['first_block_command']['cbw']['frame'], 1095)


if __name__ == '__main__':
    unittest.main()

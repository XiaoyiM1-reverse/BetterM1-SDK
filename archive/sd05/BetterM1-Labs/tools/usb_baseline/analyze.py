"""Offline Windows USBPcap classic-PCAP comparison. Python 3.10+, no I/O to devices."""

import argparse
import csv
import json
import struct
import sys
from bisect import bisect_left
from collections import Counter
from dataclasses import dataclass
from datetime import datetime, timedelta, timezone
from pathlib import Path

USB_HEADER = struct.Struct('<HQIHBHHBBI')
MAGIC = {b'\xd4\xc3\xb2\xa1': ('<', 1000), b'\xa1\xb2\xc3\xd4': ('>', 1000),
         b'\x4d\x3c\xb2\xa1': ('<', 1), b'\xa1\xb2\x3c\x4d': ('>', 1)}
EPOCH = datetime(1970, 1, 1, tzinfo=timezone.utc)
BLOCK_OPS = {0x08, 0x0a, 0x28, 0x2a, 0xa8, 0xaa, 0x88, 0x8a}
OPS = {0x00: 'TUR', 0x03: 'REQUEST_SENSE', 0x12: 'INQUIRY', 0x1a: 'MODE_SENSE_6',
       0x1b: 'START_STOP_UNIT', 0x1e: 'ALLOW_PREVENT', 0x25: 'READ_CAPACITY_10',
       0x28: 'READ_10', 0x2a: 'WRITE_10'}


@dataclass(frozen=True)
class Frame:
    n: int
    ns: int
    irp: int
    status: int
    complete: bool
    bus: int
    addr: int
    ep: int
    kind: int
    stage: int | None
    payload: bytes
    truncated: bool


def read_pcap(path):
    with Path(path).open('rb') as f:
        header = f.read(24)
        if header[:4] == b'\x0a\x0d\x0d\x0a':
            raise ValueError('PCAPNG: in Wireshark save as classic pcap (libpcap), without filtering frames')
        if len(header) != 24 or header[:4] not in MAGIC:
            raise ValueError('not a classic PCAP file')
        order, unit = MAGIC[header[:4]]
        major, minor, _, _, snap, link = struct.unpack(order + 'HHIIII', header[4:])
        if (major, minor) != (2, 4) or link & 0xffff != 249 or not snap:
            raise ValueError('requires classic PCAP 2.4 with USBPcap link type 249')
        n = 0
        while record := f.read(16):
            n += 1
            if len(record) != 16:
                raise ValueError(f'frame {n}: incomplete PCAP record header')
            sec, frac, length, original = struct.unpack(order + '4I', record)
            if not USB_HEADER.size <= length <= min(snap, original, 16 * 1024 * 1024) or frac * unit >= 10**9:
                raise ValueError(f'frame {n}: invalid length or timestamp')
            raw = f.read(length)
            if len(raw) != length:
                raise ValueError(f'frame {n}: incomplete PCAP record body')
            h, irp, status, _, info, bus, addr, ep, kind, payload_len = USB_HEADER.unpack_from(raw)
            if not USB_HEADER.size <= h <= length or h + payload_len < length:
                raise ValueError(f'frame {n}: invalid USBPcap header or payload length')
            stage = raw[USB_HEADER.size] if kind == 2 and h > USB_HEADER.size else None
            yield Frame(n, sec * 10**9 + frac * unit, irp, status, bool(info & 1),
                        bus, addr, ep, kind, stage, raw[h:h + payload_len],
                        length < original or h + payload_len > length)


def config_tree(data):
    if len(data) < 9 or data[:2] != b'\x09\x02':
        return None
    total = int.from_bytes(data[2:4], 'little')
    if not 9 <= total <= len(data):
        return None
    interfaces = []
    current = None
    i = 9
    while i < total:
        size = data[i]
        if size < 2 or i + size > total:
            return None
        d = data[i:i + size]
        if d[1] == 4 and size >= 9:
            current = dict(number=d[2], alt=d[3], cls=d[5:8].hex('/'), bulk=[])
            interfaces.append(current)
        elif d[1] == 5 and size >= 7 and current is not None and d[3] & 3 == 2:
            current['bulk'].append(d[2])
        i += size
    matches = [x['bulk'] for x in interfaces if x['cls'] == '08/06/50' and not x['alt']]
    pair = None
    if len(matches) == 1 and len(matches[0]) == 2:
        outs = [ep for ep in matches[0] if not ep & 0x80]
        ins = [ep for ep in matches[0] if ep & 0x80]
        if len(outs) == len(ins) == 1:
            pair = outs[0], ins[0]
    return dict(value=data[5], total_length=total, descriptor_hex=data[:total].hex(),
                interfaces=interfaces, bot_pair=pair)


def sense_code(p):
    if len(p) >= 14 and p[0] & 0x7f in (0x70, 0x71) and p[7] >= 6:
        return f'{p[2] & 15:02X}/{p[12]:02X}/{p[13]:02X}'
    if len(p) >= 8 and p[0] & 0x7f in (0x72, 0x73):
        return f'{p[1] & 15:02X}/{p[2]:02X}/{p[3]:02X}'
    return None


def at(f):
    return dict(frame=f.n, epoch_ns=f.ns)


class Observation:
    def __init__(self, request, response, vid, pid):
        self.report = dict(bus=response.bus, address=response.addr,
                           vid_pid=f'{vid:04X}:{pid:04X}',
                           descriptor_request=at(request), device_descriptor=at(response),
                           configurations=[], ejects=[], post_eject_no_medium=[],
                           observed_block_commands_after_eject=0, transport_errors=[],
                           incomplete_bot=[], bot_commands=0, first_block_command=None)
        self.pending = None
        self.failed_query = None
        self.pair = None

    def finish(self, reason):
        if self.pending:
            self.report['incomplete_bot'].append(dict(cbw=self.pending['cbw'],
                                                      opcode=self.pending['op'], reason=reason))
            self.pending = None

    def bulk(self, f):
        if self.pair is None or f.ep not in self.pair:
            return
        out_ep, in_ep = self.pair
        p = f.payload
        if f.complete and f.status:
            self.report['transport_errors'].append(dict(at=at(f), status=f'0x{f.status:08X}'))
            # A data-phase STALL can be followed by an authoritative BOT CSW.
            # Retain the URB status independently; do not turn it into SCSI status.
            if self.pending and not (f.status == 0xc0000004 and f.ep == in_ep
                                     and self.pending['size'] and self.pending['data_in']):
                self.pending['transport_error'] = True
            return
        if not f.complete and f.ep == out_ep and not f.truncated and len(p) == 31 and p[:4] == b'USBC':
            if not 1 <= p[14] <= 16 or p[12] not in (0, 0x80) or p[13] > 15:
                return
            self.finish('next CBW before a matching CSW')
            op = p[15]
            if op != 3 or (self.failed_query and self.failed_query['lun'] != p[13]):
                self.failed_query = None
            self.report['bot_commands'] += 1
            if op in BLOCK_OPS:
                if self.report['first_block_command'] is None:
                    self.report['first_block_command'] = dict(cbw=at(f), opcode=f'0x{op:02X}', lun=p[13])
                if any(e['lun'] == p[13] for e in self.report['ejects']):
                    self.report['observed_block_commands_after_eject'] += 1
            size = int.from_bytes(p[8:12], 'little')
            self.pending = dict(tag=p[4:8], cbw=at(f), op=op, lun=p[13], size=size, data_in=p[12] == 0x80,
                                sense=None, transport_error=False,
                                eject=(op == 0x1b and size == 0 and p[14] == 6 and p[19] & 3 == 2))
            return
        cmd = self.pending
        if not cmd or not f.complete or f.ep != in_ep or not p or f.truncated:
            return
        if len(p) != 13 or p[:4] != b'USBS' or p[4:8] != cmd['tag'] or p[12] > 2:
            if cmd['op'] == 3 and cmd['data_in'] and len(p) <= cmd['size'] and cmd['sense'] is None:
                code = sense_code(p)
                if code:
                    cmd['sense'] = dict(at=at(f), code=code)
            return
        residue = int.from_bytes(p[8:12], 'little')
        if residue > cmd['size'] or cmd['transport_error']:
            self.finish('invalid CSW residue or earlier transport error')
            self.failed_query = None
            return
        self.pending = None
        result = dict(cbw=cmd['cbw'], csw=at(f), lun=cmd['lun'], status=p[12], residue=residue)
        if cmd['eject'] and p[12] == 0 and residue == 0:
            self.report['ejects'].append(result)
        elif cmd['op'] in (0, 0x1a, 0x25) and p[12] == 1:
            self.failed_query = dict(result, opcode=OPS[cmd['op']])
        elif cmd['op'] == 3:
            candidate = self.failed_query
            if (p[12] == 0 and cmd['sense'] and cmd['sense']['code'] == '02/3A/00' and candidate
                    and any(e['lun'] == cmd['lun'] for e in self.report['ejects'])):
                self.report['post_eject_no_medium'].append(dict(failed_query=candidate,
                                                               sense=cmd['sense'], sense_csw=at(f)))
            self.failed_query = None


def correlate(markers, frames, observations):
    ordered = sorted((f.ns, f.n) for f in frames)
    times = [ns for ns, _ in ordered]
    events = [(o['device_descriptor'], 'device_descriptor') for o in observations]
    for o in observations:
        events.extend((e['csw'], 'eject_csw') for e in o['ejects'])
        events.extend((e['sense']['at'], 'no_medium_sense') for e in o['post_eject_no_medium'])
    for marker in markers:
        ns = marker['epoch_ns']
        i = bisect_left(times, ns)
        marker['capture_range_contains_marker'] = bool(times and times[0] <= ns <= times[-1])
        marker['prior_frame'] = ordered[i-1][1] if i else None
        marker['at_or_next_frame'] = ordered[i][1] if i < len(times) else None
        marker['nearby_observations'] = [dict(event=name, frame=e['frame'], delta_ns=e['epoch_ns'] - ns)
                                         for e, name in sorted(events, key=lambda x: x[0]['epoch_ns'])
                                         if abs(e['epoch_ns'] - ns) <= 10**10]
    return markers


def read_markers(path):
    if path is None:
        return []
    markers = []
    with Path(path).open(encoding='utf-8-sig', newline='') as f:
        reader = csv.DictReader(f)
        if reader.fieldnames != ['time', 'action', 'note']:
            raise ValueError('marker CSV header must be time,action,note')
        for row in reader:
            if None in row or None in row.values() or not row['action'].strip():
                raise ValueError(f'marker CSV line {reader.line_num}: missing or extra field')
            stamp = datetime.fromisoformat(row['time'].replace('Z', '+00:00'))
            if stamp.utcoffset() is None:
                raise ValueError(f'marker CSV line {reader.line_num}: explicit UTC offset required')
            ns = (stamp - EPOCH) // timedelta(microseconds=1) * 1000
            if markers and ns < markers[-1]['epoch_ns']:
                raise ValueError(f'marker CSV line {reader.line_num}: timestamp out of order')
            markers.append(dict(row, epoch_ns=ns))
    return markers


def analyze(path, markers=None, vid=0x2dbd):
    frames = list(read_pcap(path))
    controls, active, observations = {}, {}, []
    unmatched = Counter()
    for f in frames:
        key = f.bus, f.addr
        if f.kind == 3:
            if key in active:
                active[key].bulk(f)
            continue
        if f.kind != 2 or f.ep & 0x7f:
            continue
        ckey = f.bus, f.irp
        if not f.complete and f.stage == 0 and len(f.payload) >= 8:
            # IRPs can be reused; every new setup replaces a stale request.
            controls[ckey] = f
            continue
        if not f.complete or f.stage not in (1, 3):
            continue
        req = controls.pop(ckey, None)
        if not req or f.status or f.truncated:
            continue
        bm, b_request, value, _, _ = struct.unpack_from('<BBHHH', req.payload)
        if bm != 0x80 or b_request != 6:
            continue
        p = f.payload
        if value == 0x0100 and len(p) >= 18 and p[:2] == b'\x12\x01':
            if key in active:
                active.pop(key).finish('next full device descriptor on same capture address')
            if (req.bus, req.addr) != key and req.addr != 0:
                unmatched['address_change_nonzero'] += 1
                continue
            vendor, product = struct.unpack_from('<HH', p, 8)
            if vendor == vid:
                obs = Observation(req, f, vendor, product)
                observations.append(obs.report)
                active[key] = obs
        elif value >> 8 == 2 and (req.bus, req.addr) == key and key in active:
            tree = config_tree(p)
            if tree:
                obs = active[key]
                obs.report['configurations'].append(dict(tree, response=at(f)))
                pairs = {tuple(c['bot_pair']) if c['bot_pair'] else None for c in obs.report['configurations']}
                if len(pairs) != 1:
                    obs.finish('conflicting configuration descriptor endpoint candidates')
                obs.pair = next(iter(pairs)) if len(pairs) == 1 else None
    for obs in active.values():
        obs.finish('capture ended')
    return dict(capture=str(path), frames=len(frames), truncated=sum(f.truncated for f in frames),
                timestamps_out_of_order=sum(a.ns > b.ns for a, b in zip(frames, frames[1:])),
                pairing_warnings=dict(unmatched), observations=observations,
                markers=correlate(read_markers(markers), frames, observations),
                limits=['physical action and causality not established by capture or markers',
                        'controller/PHY/DMA/IRQ ownership and media flush/remount not established',
                        'descriptor anchors are observations, not unique physical sessions',
                        'missing traffic does not establish that an event did not occur'])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('captures', nargs='+', type=Path, help='one or more classic USBPcap files')
    parser.add_argument('--markers', action='append', type=Path, default=[], help='one marker CSV per capture, in order')
    parser.add_argument('--vid', type=lambda value: int(value, 16), default=0x2dbd)
    args = parser.parse_args()
    if args.markers and len(args.markers) != len(args.captures):
        parser.error('--markers count must match capture count')
    if not 0 <= args.vid <= 0xffff:
        parser.error('--vid must be a 16-bit hexadecimal value')
    try:
        reports = [analyze(path, csv_path, args.vid) for path, csv_path in zip(
            args.captures, args.markers or [None] * len(args.captures))]
        print(json.dumps(reports, indent=2, ensure_ascii=True))
    except (OSError, ValueError) as exc:
        print(f'usb-baseline: {exc}', file=sys.stderr)
        return 2
    return 0


if __name__ == '__main__':
    raise SystemExit(main())

"""Execute resident04 packaged ARM bytes with single03's OEM and CDC stubs."""
from hashlib import sha256
import importlib.util
from struct import pack, unpack
from zlib import crc32
from unicorn import UC_HOOK_MEM_WRITE
import build

# single03/check.py imports BIN and symbols from the local 'build' module.
_spec = importlib.util.spec_from_file_location('single_fixture', build.HERE.parent/'single03/check.py')
_fixture = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(_fixture)
assert _fixture.BIN == build.BIN
machine, call, sy = _fixture.machine, _fixture.call, _fixture.sy
foreground = _fixture.foreground
BUILD = 0x04000001
TOKEN = pack('<II', BUILD, 123)
SLOT = sy['slots']
PATTERN = bytes(((i*73) ^ ((i>>8)*151) ^ 0xa5) & 255 for i in range(8192))
DATA = b'preserve this upload'
BEGIN = pack('<BI', 0, len(DATA)) + sha256(DATA).digest()


class Link:
    def __init__(self, cpu, rx, tx, pump):
        self.cpu, self.rx, self.tx, self.pump = cpu, rx, tx, pump
        self.seq = self.now = 0

    def step(self, ms, count=1):
        self.now = ms & 0xffffffff
        for _ in range(count):
            assert self.pump(self.now)

    def request(self, cmd, data=b'', rc=0):
        self.seq += 1

        def frame(t, body):
            raw = b'YL\1' + pack('<BHH', t, self.seq, len(body)) + body
            return raw + pack('<I', crc32(raw))

        self.rx.extend(frame(cmd, data))
        for _ in range(12):
            self.step(self.now)
            if len(self.tx) >= 8 and len(self.tx) == 12 + int.from_bytes(self.tx[6:8], 'little'):
                body = bytes(self.tx[9:-4])
                assert not self.rx and self.tx == frame(cmd | 128, bytes([rc]) + body)
                self.tx.clear()
                if rc:
                    assert not body
                return body
        raise AssertionError(f'no reply for {cmd:#x}')

    def report(self, cmd=0x35):
        fields = unpack('<4s11I', self.request(cmd, b'' if cmd == 0x35 else TOKEN))
        assert fields[:3] == (b'RAM4', BUILD, 123) and fields[-2:] == (8192, 256)
        return fields[3:-2]


def simulate(scenario):
    # Give only the local test harness access to the simulated slot for fault injection.
    cpu = machine()
    original = _fixture.machine
    try:
        _fixture.machine = lambda: cpu
        foreground(lambda *args: scenario(Link(cpu, *args)))
    finally:
        _fixture.machine = original


def full_run(link):
    writes = []
    link.cpu.hook_add(UC_HOOK_MEM_WRITE, lambda uc, kind, addr, size, v, arg: writes.append(addr),
                      begin=SLOT, end=SLOT+8191)
    assert link.report() == (0, 0, 0, 0, 0xffffffff, 0, 0)
    link.request(0x34, TOKEN[:-1], 1)
    link.request(0x34, bytes(8), 2)
    link.request(0x35, b'x', 1)
    assert not writes
    start = 0xfffff800
    link.step(start)
    assert link.report(0x34)[0] == 1
    assert link.cpu.mem_read(SLOT, 8192) == PATTERN
    link.request(0x34, TOKEN, 2)
    link.request(0x21, BEGIN, 2)
    link.request(0x31, TOKEN+pack('<I', 1), 2)
    link.request(0x24, bytes(5), 2)
    link.step(start+999)
    assert link.report()[1:4] == (999, 0, 0)
    for sec in range(1, 301):
        link.step(start+1000*sec, 32)
        if sec in (1, 3, 299):
            assert link.report()[:4] == (1, sec*1000, sec, 0)
    assert link.report() == (2, 300000, 300, 0, 0xffffffff, 0, 0)
    assert writes == list(range(SLOT, SLOT+8192))
    link.request(0x34, TOKEN, 2)
    link.request(0x21, BEGIN)
    link.request(0x25)
    assert link.report()[0] == 2


def fault(link, off):
    link.report(0x34)
    link.step(1000, 32)
    bad = PATTERN[off] ^ 8
    link.cpu.mem_write(SLOT+off, bytes([bad]))
    link.step(2000, 32)
    expected = (3, 2000, 1, off//256, off, PATTERN[off], bad)
    assert link.report() == expected
    link.step(300000)
    assert link.report() == expected
    assert link.cpu.mem_read(SLOT+off, 1) == bytes([bad])


def ownership(link):
    link.request(0x21, BEGIN)
    link.request(0x22, bytes(4)+DATA[:3])
    link.request(0x34, TOKEN, 2)
    link.request(0x22, pack('<I', 3)+DATA[3:])
    link.request(0x23)
    link.request(0x34, TOKEN, 2)
    assert link.request(0x24, bytes(5)) == DATA
    link.request(0x21, BEGIN)
    link.request(0x25)
    assert link.report(0x34)[0] == 1
    link.request(0x20)
    link.request(0x21, BEGIN, 2)
    link.request(0x36, bytes(8), 2)
    assert link.report(0x36)[0] == 4
    link.request(0x21, BEGIN)
    link.request(0x25)
    link.request(0x33, TOKEN+pack('<I', 1))


def late_round(link):
    link.report(0x34)
    link.step(299999, 31)
    link.step(300000)
    assert link.report()[:4] == (1, 300000, 1, 1)
    link.cpu.mem_write(SLOT+8191, b'\0')
    link.step(300001, 32)
    assert link.report()[0] == 3


if __name__ == '__main__':
    if not __debug__:
        raise RuntimeError('enable Python assertions')
    image = build.BIN.read_bytes()
    assert len(image) == 0x1a020 and not sum(unpack('<26632I', image)) & 0xffffffff
    for case in ('ok', 'masked', 'corrupt', 'bad_id', 'start_fail'):
        _fixture.boot(case)
    foreground()
    simulate(full_run)
    simulate(ownership)
    simulate(late_round)
    for offset in (0, 255, 256, 8191):
        simulate(lambda link: fault(link, offset))
    print('RAM4 ARM926 OK: 8192 writes once, 300 s / 300 rounds / 9600 pages including wrap; '
          'upload exclusion, STOP, late final scan, sticky faults at 0/255/256/8191')

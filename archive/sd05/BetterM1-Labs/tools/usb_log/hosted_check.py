"""One hosted CDC run. No serial discovery or I/O without --execute.

Prepare before connection: --execute --wait-new --trace run01.jsonl
Already connected: --execute --port COM4 --trace run02.jsonl [--length 64]
Times describe host operations, not USB ACKs or device-side DTR state.
"""
import argparse
from datetime import datetime, timezone
import json
import secrets
import sys
import time

from echo_check import check_echo


USB_ID = (0xFFFE, 0x0CDC)
SIZES = tuple(n + d for n in (1024, 512, 256, 128, 64) for d in (1, 0, -1)) + (1,)
SETTLE = 1.25  # Observe removal beyond the hosted 1000 ms control timeout.


def target(comports, name=None):
    ports = list(comports())
    if name is None:
        matches = [p for p in ports if (p.vid, p.pid) == USB_ID]
        if not matches:
            return None
    else:
        matches = [p for p in ports if p.device == name]
    if len(matches) != 1 or (matches[0].vid, matches[0].pid) != USB_ID:
        raise ValueError(f'{name or "new port"}: expected one FFFE:0CDC')
    p = matches[0]
    return p.device, p.serial_number, p.location


def wait_new(comports):
    if target(comports):
        raise ValueError('disconnect existing FFFE:0CDC before --wait-new')
    print('READY: waiting for new FFFE:0CDC (90 s)', flush=True)
    deadline = time.monotonic() + 90
    while time.monotonic() < deadline:
        found = target(comports)
        if found:
            return found
        time.sleep(0.1)
    raise TimeoutError('no new FFFE:0CDC')


class TracedPort:
    """Trace the actual bytes checked by echo_check, including partial reads."""

    def __init__(self, port, log):
        self.port = port
        self.log = log

    def write(self, payload):
        self.log('write', hex=payload.hex())
        sent = self.port.write(payload)
        self.log('written', count=sent)
        return sent

    def read(self, size):
        data = self.port.read(size)
        self.log('read', requested=size, count=len(data), hex=data.hex())
        return data


def run(args, trace, serial_factory, comports):
    start = time.monotonic()
    context = {'port': args.port, 'session': 0, 'length': None}

    def log(event, **fields):
        row = dict(context, event=event, utc=datetime.now(timezone.utc).isoformat(),
                   elapsed_ms=round((time.monotonic() - start) * 1000, 3), **fields)
        print(json.dumps(row), file=trace, flush=True)

    try:
        plans = ((args.length,),) if args.length else (SIZES, (1025,))
        log('start', plans=plans, wait_new=args.wait_new, baud=115200)
        identity = wait_new(comports) if args.wait_new else target(comports, args.port)
        name, serial_number, location = identity
        context['port'] = name
        log('selected', vid_pid='FFFE:0CDC', serial=serial_number, location=location)

        def verify():
            if target(comports, None if args.wait_new else name) != identity:
                raise ValueError('FFFE:0CDC changed or disappeared')

        for session, sizes in enumerate(plans, 1):
            context.update(session=session, length=None)
            port = serial_factory(port=None, baudrate=115200, timeout=0.1, write_timeout=1)
            port.port = name
            port.dtr = port.rts = False  # Set requested levels before open.
            verify()
            log('open', dtr=False, rts=False)
            try:
                port.open()
                log('opened')
                time.sleep(SETTLE)
                verify()
                log('set_dtr', value=True)
                port.dtr = True
                log('dtr_set', value=True)
                time.sleep(SETTLE)
                verify()
                if TracedPort(port, log).read(1):
                    raise ValueError('unexpected data before first echo')
                for size in sizes:
                    context['length'] = size
                    check_echo(TracedPort(port, log), secrets.token_bytes(size), 2)
                    log('echo_ok')
                context['length'] = None
                log('set_dtr', value=False)
                port.dtr = False
                log('dtr_set', value=False)
                time.sleep(SETTLE)
                verify()
            finally:
                if port.is_open:
                    try:
                        log('close')
                    finally:
                        port.close()
                    log('closed')
            time.sleep(SETTLE)
            verify()
            log('still_present')
        log('pass')
        return 0
    except (Exception, KeyboardInterrupt) as exc:
        log('fail', error=type(exc).__name__, detail=str(exc))
        print(f'FAIL: {context}: {exc}', file=sys.stderr)
        return 1


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument('--execute', action='store_true', required=True)
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument('--wait-new', action='store_true')
    source.add_argument('--port', help='exact enumerated name, e.g. COM4')
    parser.add_argument('--trace', required=True, help='new JSONL file; never overwritten')
    parser.add_argument('--length', type=int, help='one echo only (1..1025), no reopen')
    args = parser.parse_args(argv)
    if args.length is not None and not 1 <= args.length <= 1025:
        parser.error('--length must be 1..1025')
    try:
        from serial import Serial
        from serial.tools.list_ports import comports
    except ImportError:
        parser.error('install pyserial first')
    try:
        with open(args.trace, 'x', encoding='utf-8') as trace:
            result = run(args, trace, Serial, comports)
    except OSError as exc:
        parser.error(str(exc))
    if not result:
        print(f'PASS: {args.trace}')
    return result


if __name__ == '__main__':
    raise SystemExit(main())

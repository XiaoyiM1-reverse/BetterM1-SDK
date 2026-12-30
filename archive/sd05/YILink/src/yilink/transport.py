"""Observe one RC1 LOGGER session on a worker thread (no GUI dependency)."""

import time
from collections.abc import Callable
from contextlib import closing

from serial import Serial
from serial.tools.list_ports import comports

from .protocol import HELLO, RECORDS, LoggerSession, encode

USB_ID = (0xFFFE, 0x0CDC)
WAIT_S = 60
RECEIVE_S = 115
POLL_S = 0.1


def _device():
    matches = [p.device for p in comports() if (p.vid, p.pid) == USB_ID]
    if len(matches) > 1:
        raise ValueError('ambiguous FFFE:0CDC ports')
    return matches[0] if matches else None


def _capture(port, name, report, stopped):
    session = LoggerSession()
    if stopped():
        return 'stopped'
    request = encode(HELLO, 1)
    if port.write(request) != len(request):
        raise OSError('short HELLO')
    deadline = time.monotonic() + RECEIVE_S
    while not session.complete:
        if stopped():
            return 'stopped'
        if time.monotonic() >= deadline:
            raise TimeoutError(f'incomplete, expected {session.expected}')
        chunk = port.read(512)
        if not chunk and _device() != name:
            return 'disconnected'
        for record in session.feed(chunk):
            report(**record)
    return 'complete'


def observe(emit: Callable[[dict], None], stopped: Callable[[], bool]) -> None:
    """Report one run; only a fresh observation may start a new session.

    After the validated trailer release DTR as in logger_rx, but keep polling
    for OS removal until cancelled. Neither event proves an application return.
    """
    start = time.monotonic()
    name = None
    connected = None
    complete = False

    def report(event, **fields):
        emit(dict(t_ms=round((time.monotonic() - start) * 1000), event=event, **fields))

    def finish(event, **fields):
        if connected is not None:
            fields.update(port=name, elapsed_ms=round((time.monotonic() - connected) * 1000))
        report(event, data_complete=complete, return_verified=False, **fields)

    try:
        report('ready', usb='FFFE:0CDC', wait_s=WAIT_S)
        while not stopped():
            if time.monotonic() - start >= WAIT_S:
                raise TimeoutError('enumeration')
            name = _device()
            if name:
                break
            time.sleep(POLL_S)
        if not name or stopped():
            return finish('stopped')

        with closing(Serial(name, 115200, timeout=POLL_S, write_timeout=1)) as port:
            port.dtr = True
            connected = time.monotonic()
            report('connected', port=name, dtr=True)
            outcome = _capture(port, name, report, stopped)
            complete = outcome == 'complete'
            if complete:
                report('complete', records=RECORDS)
        if not complete:
            return finish(outcome)

        while not stopped():
            if _device() != name:
                return finish('disconnected')
            time.sleep(POLL_S)
        finish('stopped')
    except (OSError, ValueError) as exc:
        # A serial I/O error alone is not evidence of device removal.
        if name and isinstance(exc, OSError):
            try:
                if _device() != name:
                    return finish('disconnected', message=str(exc))
            except (OSError, ValueError):
                pass
        finish('error', message=str(exc))

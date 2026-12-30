"""Run a bounded binary echo check on an explicitly selected test CDC port."""
import argparse
import secrets
import sys
import time


def check_echo(port, payload, timeout):
    deadline = time.monotonic() + timeout
    sent = port.write(payload)
    if sent != len(payload):
        raise ValueError(f'short write: {sent}/{len(payload)} bytes')
    received = bytearray()
    while len(received) < len(payload):
        if time.monotonic() >= deadline:
            raise TimeoutError(f'echo received {len(received)}/{len(payload)} bytes')
        received.extend(port.read(len(payload) - len(received)))
    if received != payload:
        first = next(i for i, (a, b) in enumerate(zip(payload, received)) if a != b)
        raise ValueError(f'echo differs at byte {first}')
    if port.read(1):
        raise ValueError('extra byte after echo')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('port', help='CDC port of the test ELF, e.g. COM7')
    args = parser.parse_args()
    try:
        import serial
    except ImportError:
        parser.error('pyserial is required: python -m pip install pyserial')
    try:
        with serial.Serial(args.port, 115200, timeout=0.1, write_timeout=1) as port:
            port.dtr = True
            port.reset_input_buffer()
            for size in (1, 63, 64, 65, 127, 128, 129, 257):
                check_echo(port, secrets.token_bytes(size), 2)
                print(f'PASS: {size} bytes')
    except (serial.SerialException, TimeoutError, ValueError) as error:
        print(f'FAIL: {error}', file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    raise SystemExit(main())

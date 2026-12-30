"""Receive raw CDC log bytes from a selected serial port; send no payload."""
import argparse
import sys
import time


def capture(source, sink, chunk_size=4096, limit=None):
    received = 0
    while limit is None or received < limit:
        size = chunk_size if limit is None else min(chunk_size, limit - received)
        data = source.read(size)
        if data:
            sink.write(data)
            sink.flush()
            received += len(data)
    return received


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('port', help='Explicit serial port, such as COM7 or /dev/ttyACM0')
    parser.add_argument('--output', help='Raw capture file; defaults to stdout')
    parser.add_argument('--reconnect', action='store_true', help='Retry the same port after a serial error')
    args = parser.parse_args()
    try:
        import serial
    except ImportError:
        parser.error('pyserial is required: python -m pip install pyserial')

    output = open(args.output, 'xb') if args.output else sys.stdout.buffer
    try:
        while True:
            try:
                with serial.Serial(args.port, 115200, timeout=0.25) as source:
                    source.dtr = True
                    capture(source, output)
            except serial.SerialException as error:
                print(f'{args.port}: {error}', file=sys.stderr)
                if not args.reconnect:
                    return 1
                time.sleep(1)
    except KeyboardInterrupt:
        return 0
    finally:
        if args.output:
            output.close()


if __name__ == '__main__':
    raise SystemExit(main())

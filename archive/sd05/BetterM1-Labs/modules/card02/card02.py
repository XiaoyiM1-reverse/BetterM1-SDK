"""Generate deterministic local samples or compare an independent readback."""
import argparse
import hashlib
from pathlib import Path
import sys
import zlib


HERE = Path(__file__).resolve().parent
SIZES = (0, 1, 511, 512, 513, 4096, 32768, 65537, 1048576)


def filename(size):
    return f'F{size:07d}.BIN'


def payload(size):
    # A repeated sector would hide block reorder and stale-cache errors.
    return hashlib.shake_256(f'CARD02:v1:{size}'.encode('ascii')).digest(size)


def summary(data):
    return f'{len(data)} {zlib.crc32(data):08x} {hashlib.sha256(data).hexdigest()}'


def manifest():
    rows = ['name bytes crc32 sha256']
    rows.extend(f'{filename(n)} {summary(payload(n))}' for n in SIZES)
    return '\n'.join(rows) + '\n'


def generate():
    # No user-selectable output path, no overwrites, no following a redirected folder.
    folder = HERE / 'BETTERM1'
    if folder.resolve() != folder:
        raise ValueError(f'redirected output: {folder}')
    folder.mkdir(exist_ok=True)
    for size in SIZES:
        path = folder / filename(size)
        if not path.exists():
            with path.open('xb') as stream:
                stream.write(payload(size))
    return folder


def verify(folder):
    errors = []
    for size in SIZES:
        path = folder / filename(size)
        try:
            if path.is_symlink() or not path.is_file():
                raise ValueError('missing or not a regular file')
            length = path.stat().st_size
            if length != size:
                raise ValueError(f'expected {size} bytes, got {length}')
            with path.open('rb') as stream:
                actual = stream.read(size + 1)
            expected = payload(size)
            if actual != expected:
                offset = next((i for i, (a, b) in enumerate(zip(actual, expected))
                               if a != b), min(size, len(actual)))
                raise ValueError(f'first difference at {offset}; got {summary(actual)}')
        except (OSError, ValueError) as exc:
            errors.append(f'{path}: {exc}')
    return errors


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest='action', required=True)
    commands.add_parser('generate', help='create missing local fixtures and check them')
    commands.add_parser('verify', help='compare a readback directory').add_argument(
        'folder', type=Path, help='directory containing the nine BIN files')
    args = parser.parse_args()
    try:
        if (HERE / 'manifest.txt').read_text(encoding='ascii') != manifest():
            raise ValueError('reference manifest mismatch')
        folder = generate() if args.action == 'generate' else args.folder
        errors = verify(folder)
    except (OSError, ValueError) as exc:
        parser.exit(1, f'{exc}\n')
    if errors:
        print('\n'.join(errors), file=sys.stderr)
        return 1
    print(manifest(), end='')
    print(f'OK {args.action}: {folder} ({len(SIZES)} files, {sum(SIZES)} bytes)')
    return 0


if __name__ == '__main__':
    sys.exit(main())

"""One offline YL02 session, two destinations, pinned ARM926 checks."""
import argparse
import ctypes
import hashlib
import json
import os
from pathlib import Path
import sys
from unittest.mock import patch

HERE = Path(__file__).resolve().parent
sys.dont_write_bytecode = True
sys.path.insert(0, str(HERE.parent / 'online02'))
import check_online
from check_sd import Wire
from yilink.protocol import HEADER
from yilink.transfer import BEGIN, CANCEL, CHUNK, FINISH, HELLO, RAM, READ, SD, Client, TransferError


def emit(event, **fields):
    print(json.dumps(dict(event=event, **fields), sort_keys=True), flush=True)


class TraceWire(Wire):
    seq = 0
    last = None

    def write(self, data):
        _, _, kind, seq, _ = HEADER.unpack_from(data)
        if kind not in (HELLO, BEGIN, CHUNK, FINISH, READ, CANCEL):
            raise AssertionError('unexpected command')
        if seq != self.seq + 1 or (kind == HELLO) != (seq == 1):
            raise AssertionError('expected one continuous session')
        self.seq, self.last = seq, kind
        return super().write(data)


def run(path, single=False, readonly=False):
    # Keep the loader build and compiler scratch files local to this test.
    scratch = dict.fromkeys(('TMPDIR', 'TMP', 'TEMP'), str(HERE))
    with patch.object(check_online, 'HERE', HERE), patch.dict(os.environ, scratch):
        check_online.Online.setUpClass()
    check = check_online.Online('test_elf')
    lib = ctypes.CDLL(str(path))
    wire = TraceWire(lib)
    stop = []
    client = Client(wire, stopped=lambda: bool(stop))
    cases = [(RAM, 'RAM', 'hello', 42), (SD, 'SD', 'timer', 3)]
    check.assertEqual(lib.mount02(1), 0)
    try:
        if readonly:
            prep = Client(Wire(lib))
            prep.upload(check.images['timer'], SD)
            check.assertEqual(lib.protect03(), 0)
            emit('fixture_prepared', write_protected=True)
        identity = client.hello()
        check.assertEqual(identity, b'YL02')
        emit('hello', seq=wire.seq, identity=identity.decode(),
             library_sha256=hashlib.sha256(path.read_bytes()).hexdigest())
        for dest, label, name, _ in cases:
            if readonly and dest == SD:
                continue
            client.upload(check.images[name], dest)
            emit('upload_verified', dest=label, image=name, seq=wire.seq)

        for dest, label, name, result in cases:
            data = client.download(dest)
            check.assertEqual(data, check.images[name])
            check.load(data, result)
            emit('arm_verified', dest=label, image=name, seq=wire.seq, size=len(data),
                 sha256=hashlib.sha256(data).hexdigest(), verified_return=result)
            changed = data[:-1] + bytes([data[-1] ^ 1])
            check.load(changed, None)
            emit('modified_copy_rejected', dest=label, image=name, slot_untouched=True)

        for dest, label, name, _ in cases:
            other = 'timer' if dest == RAM else 'hello'
            if readonly and dest == SD:
                with check.assertRaises(TransferError):
                    client.upload(check.images[other], dest)
                check.assertEqual(client.download(dest), check.images[name])
                check.assertEqual(lib.no_writes03(), 1)
                emit('readonly_verified', write_calls=0, seq=wire.seq)
                continue
            with check.assertRaises(InterruptedError):
                client.upload(check.images[other], dest, lambda n, total: stop.append(n))
            check.assertEqual(wire.last, CANCEL)
            stop.clear()
            if single and dest == RAM:
                with check.assertRaisesRegex(TransferError, 'status 2$'):
                    client.download(dest)
                client.upload(check.images[name], dest)
                emit('invalidated_then_recovered', dest=label, seq=wire.seq)
                continue
            check.assertEqual(client.download(dest), check.images[name])
            emit('rollback_verified', dest=label, preserved=name, seq=wire.seq)
    finally:
        check.assertEqual(lib.unmount02(1), 0)
    emit('pass', requests=wire.seq, clean_unmount=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('library', type=Path)
    parser.add_argument('--single',action='store_true')
    parser.add_argument('--readonly',action='store_true')
    args = parser.parse_args()
    try:
        run(args.library.resolve(),args.single,args.readonly)
    except Exception as error:
        emit('fail', error=type(error).__name__, detail=str(error))
        raise

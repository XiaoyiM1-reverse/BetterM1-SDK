"""In-memory update contract; no disk, device or firmware access."""

import unittest


class Volume:
    def __init__(self, active):
        self.active = active
        self.staged = None
        self.synced = None
        self.owned = self.bound = self.registered = self.opened = False
        self.trace = []

    def update(self, data, faults=()):
        if self.owned:
            return ('busy',)
        self.trace = []
        errors = []

        def attempt(step):
            self.trace.append(step)
            if step in faults:
                errors.append(step)
                return False
            return True

        if not attempt('acquire'):
            return tuple(errors)
        self.owned = True
        if attempt('bind'):
            self.bound = True
            # Immediate mount can fail after registering the work area.
            self.registered = True
            if attempt('mount') and attempt('create'):
                self.opened = True
                self.staged = b''
                self.synced = None
                if attempt('write'):
                    self.staged = data[:-1] if 'short' in faults else data
                    if len(self.staged) != len(data):
                        errors.append('short')
                    elif attempt('sync'):
                        self.synced = self.staged
                if attempt('close'):
                    self.opened = False
                if not errors and attempt('readback'):
                    observed = self.synced + b'!' if 'corrupt' in faults else self.synced
                    if observed != data:
                        errors.append('corrupt')
            if not self.opened and attempt('unmount'):
                self.registered = False
            if not self.registered and attempt('unbind'):
                self.bound = False
        if not self.bound and attempt('release'):
            self.owned = False
        # Logical selection only, not a filesystem operation after release.
        if not errors and attempt('publish'):
            self.active = self.synced
        return tuple(errors)


class UpdateTests(unittest.TestCase):
    OLD = b'old'
    NEW = bytes(range(256)) * 2 + b'\x00'
    STEPS = 'acquire bind mount create write sync close readback unmount unbind release publish'.split()

    def setUp(self):
        self.vol = Volume(self.OLD)

    def resources(self):
        v = self.vol
        return v.owned, v.bound, v.registered, v.opened

    def test_success(self):
        for payload in (self.NEW, b'', b'next'):
            self.assertEqual(self.vol.update(payload), ())
            self.assertEqual(self.vol.trace, self.STEPS)
            self.assertEqual(self.vol.active, payload)
            self.assertEqual(self.resources(), (False,) * 4)

    def test_every_single_fault(self):
        held = {'close': 4, 'unmount': 3, 'unbind': 2, 'release': 1}
        for fault in self.STEPS + ['short', 'corrupt']:
            with self.subTest(fault=fault):
                self.setUp()
                self.assertEqual(self.vol.update(self.NEW, {fault}), (fault,))
                self.assertEqual(self.vol.active, self.OLD)
                count = held.get(fault, 0)
                self.assertEqual(self.resources(), (True,) * count + (False,) * (4 - count))
                if fault != 'publish':
                    self.assertNotIn('publish', self.vol.trace)
                if count:
                    self.assertEqual(self.vol.trace[-1], fault)
                    before = self.vol.trace.copy()
                    self.assertEqual(self.vol.update(b'again'), ('busy',))
                    self.assertEqual(self.vol.trace, before)
                else:
                    self.assertEqual(self.vol.update(b'again'), ())
                    self.assertEqual(self.vol.active, b'again')

    def test_mount_failure_unregisters(self):
        self.assertEqual(self.vol.update(self.NEW, {'mount'}), ('mount',))
        self.assertEqual(self.vol.trace, 'acquire bind mount unmount unbind release'.split())

    def test_short_write_does_not_sync(self):
        self.assertEqual(self.vol.update(self.NEW, {'short'}), ('short',))
        self.assertEqual(self.vol.staged, self.NEW[:-1])
        self.assertIsNone(self.vol.synced)
        self.assertEqual(self.vol.trace, 'acquire bind mount create write close unmount unbind release'.split())

    def test_sync_and_cleanup_errors_preserved(self):
        errors = self.vol.update(self.NEW, {'sync', 'unmount'})
        self.assertEqual(errors, ('sync', 'unmount'))
        self.assertEqual(self.vol.trace[-3:], ['sync', 'close', 'unmount'])
        self.assertEqual(self.vol.active, self.OLD)
        self.assertEqual(self.resources(), (True, True, True, False))

    def test_synced_candidate_is_not_active(self):
        self.assertEqual(self.vol.update(self.NEW), ())
        self.assertEqual(self.vol.update(b'candidate', {'release'}), ('release',))
        self.assertEqual(self.vol.synced, b'candidate')
        self.assertEqual(self.vol.active, self.NEW)


if __name__ == '__main__':
    unittest.main()

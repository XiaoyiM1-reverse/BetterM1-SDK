"""Full f2 offline boot with an in-memory card; inject mode bits, NOT a USB bus."""
import sys
import build

if not __debug__:
    raise RuntimeError('assertions required')
s = build.build(True)
ref = build.src.parents[2]/'workbench/m1ref'
assert (ref/'work/test').is_dir()
sys.path.insert(0, str(ref/'tests'))
import camsim
cam = camsim.Cam(mod=False)
fs = cam.fs
data = (build.out/'M1PLUS.BIN').read_bytes()
clusters = fs.addfile(fs.root, 'M1PLUS.BIN', len(data), nofat=True)
fs.flush([fs.root, *cam.dirs.values()])
n = fs.spc*512
for i, c in enumerate(clusters):
    fs.d.put(fs.c2l(c), data[i*n:(i+1)*n])
cam.boot(); cam.settings(); cam.card_in(); cam.call_gui(0x2ef7ec)
cam.photo_page(); cam.shown(); cam.liveview(); cam.run(300)
cam.w32(0xc09b7ee4, 1)  # synthetic ready as in m1ref/tests/events.py
h = s['slot']+0x40000000+8256
seen = []
for addr in (s['observe'], s['finish'], 0x14ebb4, 0x3048, 0x290d0):
    assert addr not in cam.code_hooks
    def note(m, a=addr):
        seen.append((hex(a), round(m.ms()), m.r[0], m.who()))
    cam.code_hooks[addr] = note
camsim.half(cam)
for mode, duration in [(0, 1800), (4, 1800), (0, 3600)]:
    cam.w32(0xc146184c, mode)
    cam.run(duration)
    print('mode', mode, 'state/count/gap', cam.r32(h+16), cam.r32(h+24), cam.r32(h+28))
print('events', seen, 'errors', cam.errors[:3])
assert not cam.errors and cam.r32(h+16) == 12
assert [a for a, _, _, _ in seen] == [hex(a) for a in (s['observe'], s['finish'], 0x3048, 0x14ebb4)]
assert seen[-1][2] == 2

"""Fixed offline layout regression; no runtime image selection or board access."""
import ctypes
from hashlib import sha256
from itertools import combinations
import os
from pathlib import Path
from struct import pack, unpack_from
import subprocess
import tempfile

from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE, UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_PC, UC_ARM_REG_LR, UC_ARM_REG_SP, UC_ARM_REG_R0, UC_CPU_ARM_926

HERE = Path(__file__).resolve().parent
SDK = HERE.parents[2] / 'BetterM1-SDK'
RC = SDK.parent / 'YILoader/out/p1a-rc/experiments'
SINGLE = HERE.parents[1] / 'out/single03'
HASH = {
    'single03': '8eb3e2578dd5cc87976b46a4820d6e4399c26211fbfc5182f937db49fdd6457c',
    'hello': '8b2d9f3b972e87f8a6d6822254e46431a9757537ac601ed6d7c25fec25df6edb',
    'timer': 'fee1cbb17d538e910b35b8ab284f5b79b9361d6c48cc84ebd4a86c158270ae33',
}
BASE, ALIAS = 0x015da000, 0x40000000
SLOTS = {'hello': 0x015dd000, 'timer': 0x015e0000}


def require(ok, why):
    if not ok:
        raise ValueError(why)


def physical(a):
    p = a & 0x3fffffff
    require(a-p in (0, ALIAS, 3*ALIAS) and BASE-0x1000 <= p <= BASE+0x1b000, 'unknown alias')
    return p


def overlap(a, b):
    return max(0, min(a[1], b[1])-max(a[0], b[0]))


def conflicts(left, right):
    return {(i, j): overlap(a, b) for i, a in left.items() for j, b in right.items() if overlap(a, b)}


def inspect_elf(name, path, fixed=True):
    raw = path.read_bytes()
    if fixed:
        require(sha256(raw).hexdigest() == HASH[name], name+' version mismatch')
    require(raw[:7] == b'\x7fELF\x01\x01\x01' and unpack_from('<HH', raw, 16) == (2, 40), 'ARM32 EXEC')
    entry, ph = unpack_from('<II', raw, 24)
    stride, count = unpack_from('<HH', raw, 42)
    require(stride == 32, 'phdr')
    keys = ['hostRX', 'hostRW', 'RX', 'RW', 'tail'] if name == 'single03' else ['RX', 'RW']
    regions, data = {}, {}
    for i in range(count):
        kind, offset, va, pa, size, mem, flags, align = unpack_from('<8I', raw, ph+i*stride)
        if kind == 0x6474e551 and flags == 6:
            continue
        key = keys.pop(0)
        p = physical(va)
        require(kind == 1 and size <= mem and offset+size <= len(raw) and physical(pa) == p
                and physical(va+mem) == p+mem and align in (4, 32) and (va-offset)%align == 0
                and flags == (4 if key == 'tail' else 5 if key.endswith('RX') else 6)
                and va == p+(0 if flags == 5 else ALIAS), 'segment '+key)
        regions[key] = p, p+mem
        data[key] = raw[offset:offset+size]
        print(f'{name:8} {key:7} VA={va:08x} PA={pa:08x} RAM=[{p:08x},{p+mem:08x}) file/mem={size}/{mem}')
    require(not keys and entry == next(iter(regions.values()))[0]+(244 if name == 'single03' else 0), 'entry')
    lines = subprocess.check_output(['arm-none-eabi-nm', '--defined-only', path], text=True)
    sy = {w[2]: int(w[0], 16) for line in lines.splitlines() if len(w := line.split()) == 3}
    top = physical(sy['__stack_top'])
    require(sy['__stack_top'] == top+ALIAS and sy['__stack_guard'] == top+ALIAS-8224
            and sy['__bss_start__'] == regions['RW'][0]+ALIAS+len(data['RW'])
            and sy['__bss_end__'] == regions['RW'][1]+ALIAS, 'stack/bss')
    regions.update(guard=(top-8224, top-8192), stack=(top-8192, top))
    if name == 'single03':
        # PT_LOAD includes ELF headers, not copied by objcopy. PLUS has its own header.
        require(regions['hostRX'][0] == BASE-212 and sy['single_host'] == ALIAS+BASE+416
                and sy['slots'] == 0x415ee384, 'host layout')
        regions.update(hostRX=(entry, regions['hostRX'][1]), header=(BASE, entry),
                       front=(0x015e3fe0, 0x015e4000))
    for a, b in combinations(regions.values(), 2):
        require(not overlap(a, b), 'internal overlap')
    return regions, data


def relink(name, base, tmp, original):
    startup = SDK/'startup'
    script = (startup/'returnable.ld').read_text(encoding='utf-8')
    for old, value in [('0x415f4000', base+ALIAS+0x3000), ('0x015e4000', base+32),
                       ('0xa000', 0x7e0), ('0x415ee000', base+ALIAS+0x800)]:
        require(old in script, 'SDK script changed')
        script = script.replace(old, hex(value))
    ld, out = tmp/(name+'.ld'), tmp/(name+'.elf')
    ld.write_text(script, encoding='utf-8')
    src = [startup/'startup.S', HERE.parent/'p1a_basic'/(name+'.c')]
    if name == 'timer':
        src.append(SDK/'bsp/timer/m1_timer.c')
    subprocess.run(['arm-none-eabi-gcc', '-mcpu=arm926ej-s', '-marm', '-mfloat-abi=soft', '-Os',
                    '-Wall', '-Wextra', '-Werror', '-ffreestanding', '-fno-builtin', '-nostdlib',
                    '-fno-unwind-tables', '-fno-asynchronous-unwind-tables', '-ffunction-sections',
                    '-fdata-sections', '-Wl,-z,max-page-size=4,-z,noexecstack,--build-id=none,--gc-sections,--fatal-warnings',
                    '-I', SDK/'bsp/include', '-T', ld, *src, '-o', out], cwd=tmp, check=True,
                   env=dict(os.environ, TMP=str(tmp), TEMP=str(tmp), TMPDIR=str(tmp)))
    regions, data = inspect_elf(name, out, False)
    # Compare all linked bytes with pinned RC1, allowing only the two known literal words.
    expected = bytearray(original['RX'])
    for pos, off in ([(52, 4), (56, 0)] if name == 'hello' else [(36, 0), (40, 4)]):
        require(expected[pos:pos+4] == pack('<I', 0x415ee000+off), 'literal')
        expected[pos:pos+4] = pack('<I', base+ALIAS+0x800+off)
    require(data == {'RX': expected, 'RW': original['RW']} and regions == {
        'RX': (base+32, base+32+len(expected)), 'RW': (base+2048, base+2056),
        'guard': (base+4064, base+4096), 'stack': (base+4096, base+12288)}, 'candidate drift')
    return regions, data


def exercise(pair):
    uc = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    uc.ctl_set_cpu_model(UC_CPU_ARM_926)
    ram = ctypes.create_string_buffer(0x1b000)
    for alias in (0, ALIAS, ALIAS*3):
        uc.mem_map_ptr(BASE+alias, len(ram), 7, ctypes.addressof(ram))
    image = (SINGLE/'M1PLUS.BIN').read_bytes()
    require(sha256(image).hexdigest() == '3c4f56673f4b0ac2770fa9ce39700c24d0552ff808e941cf9409371cb2e9acfd', 'PLUS drift')
    uc.mem_write(BASE+3*ALIAS, image)
    require(uc.mem_read(BASE, len(image)) == image, 'alias backing')
    for name, (r, data) in pair.items():
        base = SLOTS[name]
        require(not any(uc.mem_read(base, 12288)), 'not blank')
        uc.mem_write(base+ALIAS, b'\xa5'*12288)
        uc.mem_write(r['RX'][0]+ALIAS, data['RX'])
        uc.mem_write(r['RW'][0]+ALIAS, data['RW']+bytes(4))
    for name in ['hello', 'timer']*2:
        r, data = pair[name]
        rw, top = r['RW'][0]+ALIAS, r['stack'][1]+ALIAS
        uc.mem_write(rw, data['RW']+bytes(4))
        before = bytes(ram)
        low = [top]

        def memory(cpu, access, addr, n, value, context):
            from unicorn import UC_MEM_READ
            literal = access == UC_MEM_READ and r['RX'][0] <= addr <= r['RX'][1]-n
            require(literal or rw <= addr <= rw+8-n or top-8192 <= addr <= top-n,
                    f'unexpected data access {addr:08x}')

        def code(cpu, addr, n, context):
            sp = cpu.reg_read(UC_ARM_REG_SP)
            require(r['RX'][0] <= addr <= r['RX'][1]-n and top-8192 <= sp <= top, 'PC/SP bounds')
            low[0] = min(low[0], sp)

        h = uc.hook_add(UC_HOOK_MEM_READ | UC_HOOK_MEM_WRITE, memory)
        c = uc.hook_add(UC_HOOK_CODE, code)
        uc.reg_write(UC_ARM_REG_SP, top)
        uc.reg_write(UC_ARM_REG_LR, BASE)
        uc.emu_start(r['RX'][0], BASE, count=64)
        uc.hook_del(h)
        uc.hook_del(c)
        result = uc.reg_read(UC_ARM_REG_R0)
        require(uc.reg_read(UC_ARM_REG_PC) == BASE and uc.reg_read(UC_ARM_REG_SP) == top
                and top-low[0] == 8 and result == (42 if name == 'hello' else 3), 'return')
        after = bytearray(ram)
        for addr, size in [(rw+4, 4), (top-8, 8)]:
            i = addr-ALIAS-BASE
            after[i:i+size] = before[i:i+size]
        require(after == before, 'unexpected RAM change')
        print(f'{name}: r0={result} SP restored, observed stack={top-low[0]} B')


def main():
    host, _ = inspect_elf('single03', SINGLE/'single03.elf')
    gap = host['hostRW'][1], host['front'][0]
    require(gap == (0x015dc1c0, 0x015e3fe0), 'host gap')
    windows = [(p, p+12288) for p in SLOTS.values()]
    require(not overlap(*windows) and all(overlap(w, gap) == 12288 for w in windows), 'reserved space')
    original = {}
    for name, length in [('hello', 60), ('timer', 52)]:
        r, data = original[name] = inspect_elf(name, RC/(name+'.elf'))
        hits = conflicts(host, r)
        print(name, hits)
        require(hits == {(k, k): n for k, n in [('RX', length), ('RW', 8), ('guard', 32), ('stack', 8192)]}, 'RC1 conflicts')
    require(sum(conflicts(original['hello'][0], original['timer'][0]).values()) == 8284, 'mutual conflict')
    with tempfile.TemporaryDirectory(dir=HERE) as tmp:
        pair = {n: relink(n, p, Path(tmp), original[n][1]) for n, p in SLOTS.items()}
        for a, b in combinations([host, pair['hello'][0], pair['timer'][0]], 2):
            require(not conflicts(a, b), 'candidate conflict')
        exercise(pair)
    print('PASS: offline only; host gap 32288 B, remaining 7712 B')


if __name__ == '__main__':
    main()

"""Unicorn ARM926 model of hosted 3.2-f2 Lab2D. No physical I/O."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import struct
import subprocess

from arm_model import Emu, STACK, STOP, UC_ARM_REG_CPSR, UC_HOOK_CODE
from check_lab2c_rtos import BASE, SYS, HOST, SYS_INITIAL, RCA, TRAMPOLINE, OEM, SECTORS


def run(body, symbols, case='normal', *, read_sector=None, capacity=SECTORS, fat=False, first=None, setup=None):
    m = Emu()
    for address in (BASE, BASE+0x40000000):
        m.load(address, body)
    values = {0xc14010d0:1, 0xc146184c:0, 0xc1513908:0, 0xc14098a0:0,
              0xc1594ca3:0, 0xc1574808:0, 0xc15747d4:0, 0xc09d929c:3,
              0xc1594c4c:capacity, 0xc1594cb5:1, 0xc1594cb8:capacity,
              0xc1594c48:0, 0xc1594cd0:RCA>>16}
    for address, value in values.items():
        m.load(address, struct.pack('<I', value))
    saved = {4:0x10000, 8:0x778899aa, 0x34:0xc0, 0x38:0x40,
             0x2c:0xc0007 if case=='already_on' else 0xc0003}
    regs = {**saved, 0x28:0xf06}
    locked = dispatch = stopped = False
    gate = SYS_INITIAL
    status = cursor = num_reads = 0
    ticks = 11999976 if case=='wrap' else 0
    present = 0x1f70000 if case=='protected' else 0x1ff0000
    source = None
    fifo = bytearray()
    written, logs, windows, returns = {}, {}, [], []

    def io_read(address, size):
        nonlocal ticks, status, cursor
        assert size == 4
        if address == SYS:
            return gate
        if address == 0x300a900c:
            return 0 if case=='dma' else 1
        if address == 0x22810050:
            return 0 if case=='bad_control' else 0xb71b0010
        if address == 0x22810054:
            if case != 'count_stop':
                ticks = (ticks + (120000 if num_reads and case=='timeout' else 120))%12000000
            return ticks
        assert gate == SYS_INITIAL|3 and locked and dispatch, hex(address)
        off = address-HOST
        if off == 0x24:
            return present | (0x800 if status&32 else 0) | (0x400 if status&16 else 0)
        if off == 0x30:
            return status
        if off == 0x10:
            return 0x900
        if off == 0x20:
            assert source is not None and cursor < 512
            word, = struct.unpack_from('<I', source, cursor)
            cursor += 4
            if cursor == 512:
                status |= 2
            return word
        return regs[off]

    def io_write(address, size, value, pc):
        nonlocal gate, status, source, cursor, num_reads
        assert size == 4 and locked and dispatch
        assert m.cpu.reg_read(UC_ARM_REG_CPSR) & 0xff == 0x13
        if address == SYS:
            assert (gate,value) in [(SYS_INITIAL|x,SYS_INITIAL|y) for x,y in ((0,2),(2,3),(3,2),(2,0))]
            gate = value
            return
        assert gate == SYS_INITIAL|3
        off = address-HOST
        if off == 0x2c:
            assert value in (0xc0003,0xc0007) and not regs[0x38]
            if case!='clock_stuck': regs[off]=value
        elif off == 0x30:
            assert not value & ~status
            status &= ~value
        elif off == 0x20:
            assert windows[-1][-1][0]==24 and len(fifo)<512
            fifo.extend(struct.pack('<I',value))
            if len(fifo)==512:
                written[regs[8]]=bytes(fifo)
                status |= 2
        elif off == 12:
            assert not status and not regs[0x38] and regs[0x2c]==0xc0007
            cmd, arg = value>>24, regs[8]
            windows[-1].append((cmd,arg))
            status = 1
            source = None
            if cmd==17:
                assert arg<capacity and regs[4]==0x10200 and value==0x113a0010
                num_reads+=1
                if case!='timeout':
                    source=written.get(arg)
                    if source is None:
                        source=read_sector(arg) if read_sector else struct.pack('<I',arg)*128
                    assert len(source)==512
                    if (case=='mismatch' and num_reads==2) or (case=='dirty' and arg==first+2) or (
                            case=='marker' and arg==first+3) or (case=='bad_back' and arg in written):
                        source=bytes([source[0]^1])+source[1:]
                    cursor=0
                    status |= 32
            elif cmd==24:
                assert not fat and first and arg==first+1+len(written) and len(written)<2
                assert arg not in (1619904,1619905) and regs[4]==0x10200 and value==0x183a0000
                assert read_sector(arg)==bytes(512) and case in ('normal','bad_back')
                fifo.clear()
                status |= 16
            else:
                assert cmd==13 and arg==RCA and value==0x0d1a0000
        else:
            assert off in saved, hex(address)
            if off==0x34:
                value &= ~0x8000
                if case=='lost_enable': value &= ~0x20
            if off==0x38 and case=='signal_stuck': value=0x40
            regs[off]=value

    def hook(cpu,address,size,_):
        nonlocal locked, dispatch, stopped
        lr, args = m.r[14], m.r[:3]
        assert cpu.reg_read(UC_ARM_REG_CPSR)&0xff==0x13
        value = 0
        if address==0x26c8c:
            assert not locked and not dispatch and args[2]==4 and not logs
            if hasattr(m,'post_override'):
                rc=m.post_override(*args)
                if rc is not None:
                    m.r[0],m.pc=rc,lr
                    return
            returns.append(lr)
            m.r[0],m.r[14],m.pc=args[1],TRAMPOLINE,args[0]
            return
        if address==TRAMPOLINE:
            lr=returns.pop()
        elif address==0x290d0:
            assert not locked and not dispatch and args[2]==512
            name=m.read_bytes(args[0],14).split(b'\0')[0].decode('ascii')
            assert name==(r'\LCDFAT.BIN' if fat else r'\LCDSTOR.BIN') and name not in logs
            logs[name]=m.read_bytes(args[1],512)
            value=1
        elif address==0x198ecc:
            assert not locked and not dispatch and args==[3,1,0]
            locked=case!='deny_lock'
            value=int(not locked)
            if locked: windows.append([])
        elif address==0x198d44:
            assert locked and args[:2]==[3,1] and gate==SYS_INITIAL
            assert all(regs[k]==saved[k] for k in saved)
            locked=False
            value=int(case=='release')
        elif address==0x5118:
            assert locked and not dispatch
            dispatch=True
        elif address==0x515c:
            assert dispatch and not locked
            dispatch=False
            if case=='swap': m.w32(0xc1594cd0,1)
        elif address==0x5e4c:
            assert args[0] in (45,53,43)
        elif address==0x32a0:
            assert not locked and not dispatch
            stopped=True
            cpu.emu_stop()
            return
        else:
            raise AssertionError(hex(address))
        m.r[0],m.pc=value,lr

    m.io_read,m.log_w=io_read,io_write
    for address in (*OEM,TRAMPOLINE):
        m.load(address,bytes(4))
        m.cpu.hook_add(UC_HOOK_CODE,hook,begin=address,end=address)
    if setup is not None:
        setup(m, lambda: not locked and not dispatch and gate == SYS_INITIAL)
    m.r[13],m.r[14]=STACK-0x20,STOP
    m.cpu.emu_start(symbols['task'],STOP,count=100000000)
    if setup is not None and not stopped and hasattr(m, 'terminal_check'):
        m.terminal_check()
    assert stopped and not returns and not status and gate==SYS_INITIAL
    for window in windows:
        if window:
            assert window[0]==window[-1]==(13,RCA)
            if not first or window is not windows[-1]:
                assert len(window)<=6 and all(c==17 for c,a in window[1:-1])
    if case=='release':
        assert not logs and len(windows)==1
        return b''
    if first and case in ('normal','bad_back'):
        assert list(written)==[first+1,first+2]
        assert all(written[first+1+i][:4]==b'LCD'+bytes([48+i]) for i in range(2))
    else:
        assert not written
    report,=logs.values()
    words=struct.unpack('<128I',report)
    assert sum(words)&0xffffffff==0 and words[5]==capacity
    if not fat and case=='normal':
        assert len(windows)==36+bool(first)
        assert [a for w in windows[:35] for c,a in w if c==17]==[
            a for n in (1,8,32,64) for a in range(n)]+list(words[32:40])
    return report


def main():
    from decode_lab2d_storage import decode
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('image',type=Path)
    a=p.parse_args()
    image=a.image.read_bytes()
    meta=json.loads(a.image.with_name('MANIFEST.json').read_text(encoding='utf8'))
    assert hashlib.sha256(image).hexdigest()==meta['image_sha256']
    assert not sum(struct.unpack(f'<{len(image)//4}I',image))&0xffffffff
    elf=a.image.with_name('lab2d_storage.elf')
    syms=subprocess.check_output(['arm-none-eabi-nm','-n',str(elf)],text=True)
    symbols={name:int(addr,16) for addr,name in re.findall(r'^([\da-f]+) \w (\S+)$',syms,re.M)}
    assert BASE+32<=symbols['task']<symbols['__image_end']==BASE+len(image)
    assert elf.with_suffix('.bin').read_bytes()==image[32:]
    cases=('normal','wrap','already_on','deny_lock','bad_control','count_stop','dma','clock_stuck',
           'signal_stuck','lost_enable','timeout','swap','mismatch','release')
    opts={}
    if meta.get('first'):
        cases=('normal','dirty','marker','protected','bad_back')
        sectors={int(k):bytes.fromhex(v) for k,v in json.loads(a.image.with_name('guards.json').read_text()).items()}
        opts=dict(first=meta['first'],capacity=meta['capacity'],read_sector=lambda lba:sectors.get(lba,bytes(512)))
    for case in cases:
        result=run(image,symbols,case,**opts)
        if result:
            info=decode(result,int(meta['tag'],0),meta.get('first'))
            assert info['passed']==(case in ('normal','wrap','already_on')), (case,info)
            print(case,hex(info['result']),info['batches'])
        else:
            print(case,'report suppressed')


if __name__=='__main__':
    main()

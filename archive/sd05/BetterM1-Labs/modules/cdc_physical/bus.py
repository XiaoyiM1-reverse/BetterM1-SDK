"""Synthetic FOTG210 host for the one-shot ARM binary. No physical I/O."""
import struct
from unicorn.arm_const import UC_ARM_REG_CPSR


class EchoPassed(Exception):
    pass


def inject_plug(m, released):
    from unicorn import UC_HOOK_CODE
    for a in (0xb1c40,0xb1cc8):
        m.load(a, struct.pack('<I',0xe92d4010))
        m.load(0x40000000+a, struct.pack('<I',0xe92d4010))
    m.load(0x1967ec,bytes(4))
    calls=[]
    def delay(cpu, addr, size, arg):
        assert released() and m.r[0]==10 and cpu.reg_read(UC_ARM_REG_CPSR)&255==0x13
        calls.append(addr)
        assert len(calls)<=3
        m.r[0]=0
        if len(calls)==3:
            branch=bytes(cpu.mem_read(0x400b1c40,4))
            assert branch[3]==0xea
            cpu.mem_write(0xb1c40,branch)
            m.pc=0xb1c40
        else:
            m.pc=m.r[14]
    m.cpu.hook_add(UC_HOOK_CODE,delay,begin=0x1967ec,end=0x1967ec)


def install(m, case, results, hosted=None):
    regs = {}
    old_read = m.io_read
    tick = polls = 0
    connected = False
    ctrl = -1
    desc = bytearray()
    tx = bytearray()
    payload = bytes((i*31+13)&255 for i in range(1025))
    sent = 0
    requests = [(128,6,256,0,18),(0,5,7,0,0),(128,6,512,0,75),
                (0,9,1,0,0),(0x21,0x20,0,0,7),(0xa1,0x21,0,0,7),(0x21,0x22,3,0,0)]
    line=struct.pack('<IBBB',115200,0,0,8)
    idle_test=hosted is not None and hosted.get('idle_test')
    if idle_test:
        requests[4:4]=[(0x80,0,0,0,2),(1,11,0,0,0),(0xa1,0x21,0,0,7),(0x21,0x22,0,0,0)]
    if idle_test and hosted.get('string_test'):
        requests.insert(10,(128,6,0x302,0x409,255))
    set_line=8 if idle_test else 4
    lifecycle=hosted and hosted.get('variant') in ('lifecycle','line_fail','line_abort')
    if lifecycle:
        requests.extend([(0x21,0x22,v,0,0) for v in (0,1,0,3)])
    u = 0x21000000
    packet = 512 if case=='mbr' else 64
    def read(addr, n):
        nonlocal tick, polls, ctrl, sent
        if addr == 0x22810054 and regs.get(0x300b0000):
            tick = (tick+1200)%12000000
            return tick
        if addr < u or addr >= u+4096:
            if addr>>12 in (0x30002,0x30089,0x300b0):
                return regs.get(addr,0)
            return old_read(addr,n)
        k = addr-u
        if k == 0x14c and connected:
            polls += 1
            if (idle_test or lifecycle) and hosted.get('idle'):
                hosted['idle']-=1
                if hosted['idle']==158 and hosted.get('variant')=='late': regs[0x144]=8
                if hosted['idle']==10 and hosted.get('variant')=='stale': regs[0x144]=8
                if not hosted['idle']: regs['next']=True
            if polls>600:
                raise AssertionError((ctrl, desc[:20], sent,len(tx),regs))
            if polls == 1:
                regs[k]=1
                if packet==512: regs[0x100]|=64
            elif ctrl == -1:
                ctrl=0
                regs[0x144]=1
            elif regs.get(0x144,0)==0 and not regs.get(0x328) and regs.pop('next',False):
                ctrl+=1
                if ctrl<len(requests):
                    regs[0x144]=9 if idle_test and ctrl==11 and hosted['variant']=='together' else 1
            if ctrl==len(requests):
                if len(tx)==len(payload):
                    assert tx==payload and regs[0x104]==135
                    results[case]=dict(bytes_echoed=len(tx),polls=polls,requests=ctrl)
                    if hosted is not None:
                        hosted['complete']=True
                    else:
                        m.cpu.emu_stop()
                    return 0
                regs[0x148]=(1<<17) | int(sent<len(payload) and sent==len(tx))
                regs[0x1b0]=min(packet,len(payload)-sent)
        return regs.get(k,0)
    def write(addr,n,v):
        nonlocal connected,sent
        assert m.cpu.reg_read(UC_ARM_REG_CPSR)&0xff==(0x13 if hosted is not None else 0xd3)
        if addr>=u+4096:
            regs[addr]=v
            return
        k=addr-u
        if k in (0x14c,0x328):
            regs[k]=regs.get(k,0)&~v
            return
        if k==0x100: v &= ~16
        if k==0x104 and hosted and hosted.get('variant')=='dar_reject': v &= ~128
        if k==0x114: connected=not(v&1)
        if k==0x120 and v&1:
            if idle_test and ctrl in (4,6): desc.clear()
            if ctrl==set_line+1:
                assert desc==line
                desc.clear()
            if ctrl in (0,2):
                assert len(desc)==requests[ctrl][-1] and desc[1]==(1 if not ctrl else 2),desc
                if ctrl==2:
                    for ep in (1,130):
                        assert bytes([7,5,ep,2])+struct.pack('<H',packet) in desc
                desc.clear()
            regs['next']=True
            regs[0x144]=8
            variant=hosted.get('variant') if hosted else None
            if lifecycle and ctrl in (4,6,7,8,9,10):
                regs[0x144]=0
                regs['next']=False
                hosted['idle']=40
                if ctrl==7 and variant!='lifecycle': regs[0x144]=16 if variant=='line_fail' else 32
            if ctrl==3 and variant in ('config_gap','all_gap','dar_loss'):
                assert regs[0x104]==0x87
                regs[0x144]=0
            if variant=='all_gap' and ctrl<10: regs[0x144]=0
            if variant=='dar_loss' and ctrl==10: regs[0x104]&=~128
            if variant=='no_read_end' and requests[ctrl][0]&128:
                regs[0x144]=0
            if (variant=='addr_timeout' and ctrl==1) or (variant=='config_timeout' and ctrl==3):
                regs[0x144]=0
                regs['next']=False
                hosted['idle']=200
            if idle_test and ctrl==len(requests)-2:
                if ctrl==10:
                    assert len(desc)==36 and desc[2:].decode('utf-16le')=='BetterM1 CDC Echo',desc
                    desc.clear()
                regs[0x144]=0
                regs['next']=False
                hosted['idle']=1 if variant in ('resync','together') else 160
                if variant=='cx_fail': regs[0x144]=16
                if variant=='cx_abort': regs[0x144]=32
            v &= ~1
        if k in (0x300,0x308,0x310,0x318) and v&1:
            slot=regs[k+4]
            count=(v>>8)&0x1ffff
            assert slot%32==0 and 0x415e4000<=slot<=0x415f1fe0-512 and count<=packet
            if k==0x300 and not v&2 and count==7:
                assert ctrl==set_line
                m.cpu.mem_write(slot,line)
                regs[0x144]=0
            elif k==0x300 and not v&2:
                assert count==8
                m.cpu.mem_write(slot,struct.pack('<BBHHH',*requests[ctrl]))
                regs[0x144]=4 if ctrl==set_line else 0
                if ctrl==set_line: regs[0x120]=7<<24
            elif k==0x300:
                desc.extend(m.read_bytes(slot,count))
                regs[0x144]=2
            elif k==0x308:
                assert not v&2 and count
                m.cpu.mem_write(slot,payload[sent:sent+count]); sent+=count
                regs[0x148]&=~3
            else:
                assert k==0x310 and v&2
                tx.extend(m.read_bytes(slot,count))
            regs[0x328]=1<<((k-0x300)//8)
            v &= ~1
        regs[k]=v
    m.io_read=read
    for page in (u,0x30002000,0x30089000,0x300b0000):
        m.cpu.mmio_map(page,4096,lambda cpu,o,n,p:read(p+o,n),page,
                       lambda cpu,o,n,v,p:write(p+o,n,v),page)

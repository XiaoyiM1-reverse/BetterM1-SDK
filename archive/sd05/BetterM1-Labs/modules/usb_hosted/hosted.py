"""Build the f2 admission probe, or decode a physical report."""
import json
from pathlib import Path
import secrets
import struct
import sys

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE.parent / d) for d in ('irq_window', 'cdc_physical', 'usb_gate')]
import window
from gate import PLUG, UNPLUG, OLD, MODE, DELAY, VIEW

ERRORS = ('ok','entry mismatch','mode active','delay','text conflict',
          'pre heartbeat','plug timeout','link changed','post heartbeat',
          'hook changed','tick or CPSR')


def decode(meta,data):
    w=struct.unpack('<128I',data)
    tag=meta['tag']
    owner=meta['profile']=='owner'
    if (meta['profile'] not in ('hosted','owner') or not tag or sum(w)&0xffffffff or
            w[:5]!=(0x54414644,1,0,0,tag) or w[16:20]!=(meta['crc'],meta['size'],0,3) or
            w[24:30]!=(0,meta['size'],0,2,0x015e4000,2) or
            w[31:36]!=(0,0x32475845,1,0x454c4601,1)):
        raise ValueError('host status, checksum or binding')
    g=w[64:127]
    if (g[:3]!=(0x32475355 if owner and g[8] else 0x31475355,tag,0x415f4000) or
            (not owner and g[16]!=0x31444855) or
            g[12]>=len(ERRORS) or g[13]>2000 or g[18]>(2000 if owner else 100) or g[8]>1 or g[14]>1 or
            (g[12] in (1,5)) == bool(g[8])):
        raise ValueError('diagnostic layout')
    def beat(i):
        t,rc,ack,seen,waits=g[i:i+5]
        if seen>1 or waits>200 or (rc and seen):
            raise ValueError('invalid callback')
        return dict(post_rc=rc,ack=bool(seen),waits=waits,
                    observed_ticks=(ack-t)&0xffffffff if seen else None)
    def snap(i):
        t,mode,ctrl,count,clock,new,old,cpsr=g[i:i+8]
        return dict(tick=t,mode=mode,control=hex(ctrl),counter=count,clock=hex(clock),
                    clock_bit6=bool(clock&64),photo=[new,old],cpsr=hex(cpsr))
    pre,post=beat(24),beat(29)
    snapshots=[snap(i) for i in (34,42,50)]
    restored=g[10:12]==(OLD,OLD) and g[15]==19
    if not g[12] and not (g[8] and not g[3] and g[4:6]==(OLD,OLD) and
            g[6:8]==(1,0) and not g[9] and restored and g[14] and
            (g[18]>0 and ((g[50]-g[42])&0xffffffff)>=15000 if owner else g[18]==100) and
            not g[20] and g[21]==31 and pre['ack'] and post['ack'] and g[50]!=g[42] and
            all(not s['mode'] and s['cpsr']=='0x13' for s in snapshots)):
        raise ValueError('inconsistent success')
    details={}
    if owner and g[8]:
        names=['mode','clock6','event','oem_isr','irq52_enabled','irq52_pending','unknown_base','slot_change']
        if any(x>255 for x in (g[16],g[17],g[23])): raise ValueError('invalid flags')
        if not g[12] and ((g[16]|g[17]|g[23])&1 or g[19]!=g[50] and (g[19]-g[50])&0xffffffff > 0x7fffffff):
            raise ValueError('inconsistent mode or time')
        details=dict(before_flags=g[16],plug_flags=g[17],interval_flags=g[23],
            observations=[s for i,s in enumerate(names) if (g[16]|g[17]|g[23])&(1<<i)],
            initial_slots=list(map(hex,g[58:61])),last_slots=list(map(hex,g[61:63])),
            first_interval_flag_tick=g[22],elapsed_ticks=(g[50]-g[42])&0xffffffff if g[18] else None)
    return dict(**details,tag=hex(tag),diagnostic=ERRORS[g[12]],plugs=g[6],unplugs=g[7],
                restored=restored,pre=pre,post=post,snapshots=snapshots,
                wait_calls=g[13],post_delays=g[18],cdc_authorized=False)


def verify(pair,out,body,symbols,test,meta):
    import check_lab2d_storage as base
    from unicorn.arm_const import UC_ARM_REG_CPSR
    original,oem=pair.run,base.OEM
    base.OEM=tuple(a for a in oem if a!=DELAY)
    scenario_name='normal'
    def run(*args,setup,**kw):
        case=args[2]
        def exercise(scenario):
            def init(m,released):
                setup(m,released)
                posts=[]
                def post(fn,arg,size):
                    if not pair.BASE <= fn < pair.BASE+4096: return None
                    posts.append(fn)
                    if len(posts)==1 and scenario=='reject': return 1
                    if len(posts)==2 and scenario=='lost': return 0
                    return None
                m.post_override=post
                for a in (PLUG,UNPLUG):
                    m.load(a,struct.pack('<I',OLD))
                    m.load(VIEW+a,struct.pack('<I',0 if scenario=='wrong' and a==PLUG else OLD))
                m.load(0x415ca5b4,bytes(4))
                for a in (0xc15cb3a8,0xc15cb7b4,0xc159c314): m.load(a,bytes(4))
                m.load(0xc14de474,struct.pack('<I',0 if scenario=='base' else 0x22800000))
                def irq(cpu,offset,size,arg):
                    assert offset in (8,40) and size==4 and scenario!='base'
                    return (1<<20) if scenario=='irq' and calls==12 else 0
                m.cpu.mmio_map(0x22800000,4096,irq,None,None,None)
                m.load(DELAY,bytes(4))
                m.cpu.mmio_map(0x300b0000,4096,lambda *a: 0x08,None,None,None)
                calls=0
                def delay(cpu,addr,size,arg):
                    nonlocal calls
                    assert released() and m.r[0] in (1,10) and cpu.reg_read(UC_ARM_REG_CPSR)&255==19
                    calls+=1
                    if scenario=='irq' and calls==12: m.w32(0xc15cb3a8,0x2ec9a0)
                    if scenario!='frozen': m.w32(0x415ca5b4,calls*10)
                    m.r[0]=int(scenario=='delay')
                    if calls==3 and scenario!='timeout':
                        cpu.mem_write(PLUG,bytes(cpu.mem_read(VIEW+PLUG,4)))
                        m.pc=PLUG
                    elif calls==5 and scenario=='unplug':
                        cpu.mem_write(UNPLUG,bytes(cpu.mem_read(VIEW+UNPLUG,4)))
                        m.pc=UNPLUG
                    else: m.pc=m.r[14]
                m.cpu.hook_add(pair.UC_HOOK_CODE,delay,begin=DELAY,end=DELAY)
            return original(*args,setup=init,**kw)
        data=exercise(scenario_name)
        if case in ('normal','mbr'):
            result=decode(meta,data)
            if scenario_name in ('irq','base'):
                assert result['interval_flags']==(184 if scenario_name=='irq' else 64),result
                assert not result['cdc_authorized'] and result['restored']
                meta.setdefault('ownership_cases',{})[scenario_name]=result['observations']
                return data
            if scenario_name!='normal':
                assert result['diagnostic']=={'wrong':'entry mismatch','delay':'delay','frozen':'tick or CPSR',
                    'unplug':'link changed','timeout':'plug timeout',
                    'reject':'pre heartbeat','lost':'post heartbeat'}[scenario_name],result
                assert result['restored']==(scenario_name not in ('wrong','reject'))
                if scenario_name=='lost': assert not result['post']['ack'] and result['post']['waits']==200
                meta.setdefault('faults',{})[scenario_name]=result['diagnostic']
                return data
            assert result['diagnostic']=='ok' and result['wait_calls']==3
            meta['simulation']=result
            (out/'MODEL-ONLY.bin').write_bytes(data)
            for index in (4,35,70,76,80,82,85,91,96,121):
                w=list(struct.unpack('<128I',data));w[index]=2001 if index==82 else w[index]^1;w[-1]=-sum(w[:-1])&0xffffffff
                try: decode(meta,struct.pack('<128I',*w))
                except ValueError: continue
                raise AssertionError(index)
        return data
    pair.run=run
    try:
        for scenario_name in ('wrong','delay','frozen','unplug','timeout','reject','lost','irq','base','normal'):
            results=pair.regress(out,body,symbols,test,True)
        return results
    finally: pair.run,base.OEM=original,oem


if __name__=='__main__':
    if len(sys.argv)==4 and sys.argv[1]=='decode':
        print(json.dumps(decode(json.loads(Path(sys.argv[2]).read_bytes()),Path(sys.argv[3]).read_bytes()),indent=2))
    elif len(sys.argv)==1 and __debug__:
        import pair
        root=pair.ROOT/'out/usb-hosted'/secrets.token_hex(4)
        root.mkdir(parents=True)
        window.build(pair,root,'owner',guest=HERE.parent/'usb_gate/gate.c',extra=('-DHOSTED_DIAG','-DHOSTED_OWNER'),
                     host_extra=('-DHOSTED_DIAG','-DHOSTED_OWNER','-DUSB_GATE_REPORT'),verify=verify)
    else: raise SystemExit('hosted.py [decode MANIFEST.json LCDFAT.BIN]')

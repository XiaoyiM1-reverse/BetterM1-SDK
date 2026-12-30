"""ARM snapshot and YL02 readback from sparse FAT32. Substitute sector IO only."""
import build
from struct import pack,pack_into
build.OUT=build.HERE/'out05'
build.ELF=build.OUT/'sd05.elf'
build.BIN=build.OUT/'M1PLUS.BIN'
import check
from unicorn import UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_R0,UC_ARM_REG_R1,UC_ARM_REG_R2,UC_ARM_REG_PC,UC_ARM_REG_LR

def test(data, missing=False, fault=False, combined=False):
    sectors={}
    def page(i):return sectors.setdefault(i,bytearray(512))
    boot=page(0);boot[:3]=b'\xeb\x58\x90';boot[82:90]=b'FAT32   ';boot[510:]=b'\x55\xaa'
    pack_into('<HBHBHHBH',boot,11,512,1,32,1,0,0,248,0)
    pack_into('<IIHHI',boot,32,131072,1024,0,0,2)
    def entry(lba,name,attr,cl,n):
        p=page(lba);p[:11]=name;p[11]=attr;pack_into('<HI',p,26,cl,n)
    entry(1056,b'BETTERM1   ',16,3,0)
    if not missing:entry(1057,b'TEST    ELF',32,4,len(data))
    for i in range(4):pack_into('<I',page(32),4*i,0xfffffff)
    for off in range(0,len(data),512):
        cl=4+off//512*2
        pack_into('<I',page(32),4*cl,cl+2 if off+512<len(data) else 0xfffffff)
        page(1054+cl)[:]=data[off:off+512].ljust(512,b'\0')
    def case(link):
        cpu=link.cpu
        def io(uc,addr,size,ctx):
            lba=uc.reg_read(UC_ARM_REG_R0);assert uc.reg_read(UC_ARM_REG_R1)==1
            uc.mem_write(uc.reg_read(UC_ARM_REG_R2),bytes(page(lba)))
            uc.reg_write(UC_ARM_REG_R0,int(fault and lba==1058));uc.reg_write(UC_ARM_REG_PC,uc.reg_read(UC_ARM_REG_LR))
        read=check.sy['d_host_read'];cpu.hook_add(UC_HOOK_CODE,io,None,read,read)
        count=check.sy['d_host_count']
        cpu.mem_write(count,pack('<II',0xe3a00802,0xe12fff1e))
        report=0x415da000+0x9000
        check.call(cpu,check.sy['snapshot_read'],report)
        if combined:
            from unittest.mock import patch
            import sys,json
            sys.path.insert(0,str(build.SDK.parent/'YILink/src'))
            from yilink.acceptance import run
            from yilink.verify_session import verify
            class Port:
                is_open=True
                now=0
                def close(self):self.is_open=False
                def write(self,b):link.rx.extend(b);return len(b)
                def sleep(self,t):
                    self.now+=round(t*1000);link.step(self.now,35)
                def read(self,n):
                    self.now+=1;link.step(self.now);v=bytes(link.tx[:n]);del link.tx[:n];return v
            port=Port();log=build.OUT/'combined.jsonl'
            with patch('yilink.debug_client.Serial',return_value=port) as factory,log.open('w') as f:
                run('SIM',f,300,lambda:port.now/1000,port.sleep,resident=True,
                    samples=((build.YL/'out/p1a-rc/experiments/hello.elf').read_bytes(),data))
                factory.assert_called_once()
            with log.open() as f:print(verify(map(json.loads,f),300))
            return
        assert link.request(32)==b'YL02'
        if missing or fault or not 0<len(data)<=8192:
            link.request(36,pack('<BI',1,0),5);return
        output=b''.join(link.request(36,pack('<BI',1,i)) for i in range(0,len(data)+1,124))
        assert output==data
        link.request(33,pack('<BI32s',1,1,bytes(32)),5)
    check.simulate(case)

if __name__=='__main__':
    assert __debug__
    for n in [0,1,124,513,1216,8192,8193]:test(bytes(i%251 for i in range(n)))
    test(b'x',True);test(b'x',fault=True)
    print('SD05: 9 ARM FAT32 + YL02 scenarios passed')
    test((build.YL/'out/p1a-rc/experiments/timer.elf').read_bytes(),combined=True)

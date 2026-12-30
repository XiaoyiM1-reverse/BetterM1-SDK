"""One-port Alpha 3 acceptance. No file execution, SD access or automatic retries."""
import argparse
import hashlib
import json
from pathlib import Path
import time
from .compat import verify_loader
from .debug_client import DebugClient, PAUSED, DONE, RUNNING
from .transfer import Client, RAM


def run(port, log, hold, clock=time.monotonic, sleep=time.sleep, *, resident=False, samples=None, notify=None, cancelled=lambda:False):
    start = clock()
    def show(text):
        if notify:
            notify(text)
        else:
            print(text,flush=True)
    def record(event, **fields):
        print(json.dumps(dict(event=event, host_ms=int((clock()-start)*1000), **fields)),
              file=log, flush=True)
        if event=='ram4' and fields['rounds']!=getattr(record,'last',None):
            record.last=fields['rounds']
            show(f"RAM 驻留 {fields['ms']/1000:.1f}/300 s · {fields['rounds']} 轮")
        if event=='readback': show(f"RAM {fields['size']} B 回读一致")
        if event=='fixed': show(f"内置自测 {fields['number']} 返回 {fields['result']}")
        if event=='ack': show(f"已确认 {fields['command']}")
        if event!='failed' and cancelled(): raise InterruptedError('用户已停止')
    debug = DebugClient(port)
    debug.before_close=lambda message:show(f'通信异常 · {message} · 正在释放串口，请勿重复连接')
    try:
        status = debug.connect()
        identity = status.identity[:2]
        def check(s, point, hit, watch, state=PAUSED):
            record('snapshot', **vars(s))
            if (s.identity[:2] != identity or s.build != (0x05000001 if samples else 0x04000001 if resident else 0x02000001) or
                    (s.point,s.hit,s.watch,s.state) != (point,hit,watch,state)):
                raise ValueError('unexpected checkpoint or device changed')
        check(status, 0, 1, 0)
        show(f'已连接 {port} · Build {status.build:08X} · 会话 {status.session:08X}')
        files = Client(debug.stream,stopped=cancelled)
        if samples:
            show('正在读取 SD 启动快照…')
            if files.download(1)!=samples[1]:
                raise ValueError('SD05 snapshot mismatch')
            show(f'SD 快照 {len(samples[1])} B 逐字节一致')
        first = status.elapsed_ms
        deadline = clock()+hold
        passed = not resident
        if resident:
            if hold != 300 or debug.residency()[0] != 0:
                raise ValueError('RAM4 requires a new idle session and 300 s')
            if debug.residency(0x34)[0] != 1:
                raise ValueError('RAM4 did not start')
        while clock()<deadline or not passed:
            sleep(.25)
            status = debug.query()
            check(status, 0, 1, 0)
            if not passed:
                state,ms,rounds,page,bad,want,got,size,block = debug.residency()
                record('ram4',session=status.session,state=state,ms=ms,rounds=rounds,page=page,
                       bad=bad,want=want,got=got,size=size,block=block)
                if state not in (1,2) or bad != 0xffffffff or clock()>deadline+15:
                    raise ValueError('RAM4 failed or deadline exceeded')
                passed = state==2
                if passed and (ms<300000 or not rounds or page):
                    raise ValueError('RAM4 incomplete')
        if (status.elapsed_ms-first) % 2**32 < hold*950:
            raise ValueError('device clock did not advance sufficiently')
        for size in (8192, 32):
            data = hashlib.shake_256(f'Alpha3-{size}'.encode()).digest(size)
            files.upload(data,RAM)
            if files.download(RAM) != data:
                raise ValueError('independent readback mismatch')
            record('readback', session=status.session, size=size, sha256=hashlib.sha256(data).hexdigest())
            check(debug.query(),0,1,0)
        if samples:
            files.upload(samples[0],RAM)
            for idx,expected in enumerate((42,3)):
                if files.download(idx)!=samples[idx]:
                    raise ValueError('fixture mismatch')
                session,number,result=debug.fixed_test(idx)
                if (session,number,result)!=(status.session,idx+1,expected):
                    raise ValueError('self-test mismatch')
                record('fixed',session=session,number=number,result=result,sha256=hashlib.sha256(samples[idx]).hexdigest())
                check(debug.query(),0,1,0)
        for action, point, hit, watch in ((debug.resume,1,2,1),(debug.step,2,3,3),
                                           (debug.step,3,4,6),(debug.resume,3,5,6)):
            ack = action()
            record('ack', command=action.__name__, **vars(ack))
            deadline = clock()+3
            while True:
                sleep(.05)
                status = debug.query()
                if status.state != RUNNING:
                    break
                if clock() >= deadline:
                    raise TimeoutError('next checkpoint missing')
            check(status,point,hit,watch,DONE if hit == 5 else PAUSED)
        if status.result != 0:
            raise ValueError('unexpected result')
        record('application_pass',session=status.session,return_verified=False)
    except Exception as exc:
        record('failed',error=str(exc))
        raise
    finally:
        debug.close()


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--execute',action='store_true',required=True)
    parser.add_argument('--image',type=Path,required=True)
    parser.add_argument('--log',type=Path,required=True)
    parser.add_argument('--hello',type=Path)
    parser.add_argument('--hold',type=int,choices=[0,180,300,1800],default=300)
    args=parser.parse_args()
    version = verify_loader(args.image)
    resident = version in ('0.2.0a4-RAM4','0.2.0a5-SD05')
    samples=None
    if version=='0.2.0a5-SD05':
        if not args.hello: parser.error('--hello required')
        samples=(args.hello.read_bytes(),(args.image.parent/'BETTERM1/TEST.ELF').read_bytes())
    if version != '0.2.0a3-SINGLE' and not (resident and args.hold==300):
        parser.error('requires Alpha 3 or RAM4 with --hold 300')
    from serial.tools.list_ports import comports
    from .transport import USB_ID
    deadline=time.monotonic()+90
    print('Waiting for FFFE:0CDC (90s)...',flush=True)
    while True:
        ports=[p.device for p in comports() if (p.vid,p.pid)==USB_ID]
        if ports or time.monotonic()>=deadline:
            break
        time.sleep(.25)
    if len(ports)!=1:
        parser.error('expected one FFFE:0CDC device')
    with args.log.open('x',encoding='utf8') as log:
        run(ports[0], log, args.hold,resident=resident,samples=samples)
    from .verify_session import verify
    with args.log.open(encoding='utf8') as log:
        print(verify(map(json.loads,log),args.hold))
    print('DBG2 application PASS; verify camera return separately')


if __name__=='__main__':
    main()

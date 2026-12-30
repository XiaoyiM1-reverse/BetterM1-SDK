"""Offline verification of a single03 acceptance JSONL; never opens a port."""
import argparse
import hashlib
import json
from pathlib import Path


def verify(rows, hold):
    identity = None
    last = first = start = None
    last_host = worst = count = stage = readbacks = 0
    done = False
    previous = None
    ram_done = False
    rounds = ms = 0
    fixed = 0
    for line, event in enumerate(rows, 1):
        def require(ok):
            if not ok:
                raise ValueError(f'event {line}: invalid {kind} at stage {stage}')
        kind = event['event']
        require(not done and event['host_ms'] >= last_host)
        worst = max(worst, event['host_ms'] - last_host)
        last_host = event['host_ms']
        if identity is None:
            require(kind == 'snapshot')
            identity = event['session']
            build = event['build']
            require(build in (0x02000001,0x04000001,0x05000001))
            first = event['elapsed_ms']
            start = last_host
        require(event['session'] == identity)
        if kind in ('snapshot','ack'):
            require(event['build'] == build)
            now = event['elapsed_ms']
            if last is not None:
                require((now-last) % 2**32 < 2**31)
            last = now
        if kind == 'snapshot':
            count += 1
            require((event['hit'],event['point'],event['watch'],event['state']) ==
                    (stage+1,min(stage,3),(0,1,3,6,6)[stage],3 if stage==4 else 2))
            require(event['result'] == 0)
        elif kind == 'ram4':
            require(build in (0x04000001,0x05000001) and previous == 'snapshot' and not ram_done and not readbacks)
            require(event['state'] in (1,2) and event['bad']==0xffffffff and event['size']==8192
                    and event['block']==256 and 0<=event['page']<32 and not (event['want'] or event['got']))
            require(rounds<=event['rounds']<=event['ms']//1000 and ms<=event['ms']<=315000)
            rounds,ms=event['rounds'],event['ms']
            ram_done=event['state']==2
            if ram_done:
                require(ms>=300000 and last_host-start>=299999 and rounds>0 and event['page']==0
                        and (last-first)%2**32>=285000)
        elif kind == 'readback':
            require(build==0x02000001 or ram_done)
            require(previous in ('snapshot','ram4') and stage == 0 and readbacks < 2
                    and (last-first)%2**32 >= 950*hold and last_host-start >= hold*1000-1)
            size = (8192,32)[readbacks]
            payload = hashlib.shake_256(f'Alpha3-{size}'.encode()).digest(size)
            require(event['size'] == size and event['sha256'] == hashlib.sha256(payload).hexdigest())
            readbacks += 1
        elif kind == 'fixed':
            require(build==0x05000001 and previous=='snapshot' and not stage and readbacks==2 and fixed<2)
            require(event['number']==fixed+1 and event['result']==(42,3)[fixed] and event['sha256']==('8b2d9f3b972e87f8a6d6822254e46431a9757537ac601ed6d7c25fec25df6edb','fee1cbb17d538e910b35b8ab284f5b79b9361d6c48cc84ebd4a86c158270ae33')[fixed])
            fixed+=1
        elif kind == 'ack':
            require(build!=0x05000001 or fixed==2)
            require(previous == 'snapshot' and readbacks == 2 and stage < 4
                    and event['hit'] == stage+1 and event['state']==1)
            require(event['command'] == ('resume','step','step','resume')[stage])
            stage += 1
        elif kind == 'application_pass':
            require(stage == 4 and previous == 'snapshot' and event['return_verified'] is False)
            done = True
        else:
            require(False)
        previous = kind
    if not count:
        raise ValueError('empty session')
    return dict(status='PASS' if done else 'INCOMPLETE', session=identity, snapshots=count,ram_rounds=rounds,ram_ms=ms,
                host_span_ms=last_host-start, device_span_ms=(last-first)%2**32,
                max_event_gap_ms=worst,readbacks=readbacks,actions=stage,return_verified=False)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('log',type=Path)
    parser.add_argument('--hold',type=int,choices=[0,180,300,1800],default=300)
    args = parser.parse_args()
    with args.log.open(encoding='utf8') as stream:
        result = verify(map(json.loads,stream),args.hold)
    print(json.dumps(result))
    raise SystemExit(0 if result['status']=='PASS' else 2)

"""Use real host clients with emulated CDC and the packaged ARM foreground."""
from pathlib import Path
from unittest.mock import patch
import sys
from check import foreground, BIN
sys.path.insert(0,str(Path(__file__).resolve().parents[3]/'YILink/src'))
from yilink.acceptance import run
from yilink.compat import verify_loader


def exercise(rx,tx,pump):
    class Port:
        is_open = True
        now = 0
        def close(self):
            self.is_open = False
        def write(self,data):
            assert self.is_open and not rx and not tx
            rx.extend(data)
            return len(data)
        def read(self,n):
            self.now += 1
            assert pump(self.now)
            b = bytes(tx[:n])
            del tx[:n]
            return b
        def sleep(self,t):
            self.now += round(1000*t)
            assert pump(self.now)
    p = Port()
    with patch('yilink.debug_client.Serial',return_value=p) as factory:
        with (BIN.parent/'acceptance.jsonl').open('w',encoding='utf8') as log:
            run('SIM',log,300,lambda:p.now/1000,p.sleep)
        factory.assert_called_once()
        assert not p.is_open and not rx and not tx and p.now>=300000
        print('SIM PASS: one port; device ms',p.now)


if __name__=='__main__':
    if not __debug__ or verify_loader(BIN)!='0.2.0a3-SINGLE':
        raise RuntimeError('requires assertions and pinned single03')
    foreground(exercise)

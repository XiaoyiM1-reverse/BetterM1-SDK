import hashlib
import unittest
from yilink.verify_session import verify


def fixture():
    rows=[]
    def add(event, **data):
        now = len(rows)*250
        rows.append(dict(event=event, session=123, build=0x02000001,
                         elapsed_ms=(0xffffff00+now)%2**32, host_ms=now, **data))
    def snap(i):
        add('snapshot', hit=i+1, point=min(i,3), watch=[0,1,3,6,6][i],
            state=3 if i==4 else 2, result=0)
    snap(0)
    for n in (8192,32):
        data=hashlib.shake_256(f'Alpha3-{n}'.encode()).digest(n)
        add('readback',size=n,sha256=hashlib.sha256(data).hexdigest())
        snap(0)
    for i,cmd in enumerate(('resume','step','step','resume')):
        add('ack',command=cmd,hit=i+1,state=1)
        snap(i+1)
    add('application_pass',return_verified=False)
    return rows


class Evidence(unittest.TestCase):
    def test_combined(self):
        rows=fixture()
        for i,row in enumerate(rows):
            row['build']=0x04000001
            row['host_ms']=0 if not i else 300000+i*250
            row['elapsed_ms']=row['host_ms']
        rows[1:1]=[dict(rows[0],host_ms=300000,elapsed_ms=300000),
                   dict(event='ram4',host_ms=300000,session=123,state=2,ms=300000,
                        rounds=296,page=0,bad=0xffffffff,want=0,got=0,size=8192,block=256)]
        self.assertEqual(verify(rows,300)['ram_rounds'],296)
        for key,value in [('rounds',301),('state',3),('bad',0),('size',4096),('ms',299999)]:
            with self.subTest(key=key),self.assertRaises(ValueError):
                verify(rows[:2]+[{**rows[2],key:value}]+rows[3:],300)
        with self.assertRaises(ValueError): verify(rows[:2]+rows[3:],300)

    def test_wrap_and_missing_end(self):
        rows=fixture()
        self.assertEqual(verify(rows,0)['status'],'PASS')
        self.assertEqual(verify(rows[:-1],0)['status'],'INCOMPLETE')
        with self.assertRaises(ValueError): verify(rows,300)

    def test_corruption(self):
        for i,k,v in ((1,'sha256','bad'),(5,'command','step'),(7,'session',2),
                      (10,'watch',0),(-2,'result',1),(-1,'return_verified',True)):
            rows=fixture()
            rows[i][k]=v
            with self.assertRaises(ValueError): verify(rows,0)

    def test_missing_step(self):
        rows=fixture()
        del rows[6]
        with self.assertRaises(ValueError): verify(rows,0)

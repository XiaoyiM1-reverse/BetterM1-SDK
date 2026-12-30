"""Wait for one newly enumerated experimental CDC port and verify echo."""
import time
from serial.tools.list_ports import comports
from echo_check import main
import sys

def ports():
    return [p.device for p in comports() if (p.vid,p.pid)==(0xfffe,0x0cdc)]

if __name__=='__main__':
    if ports():
        raise SystemExit('Disconnect existing FFFE:0CDC before starting')
    print('READY: waiting for FFFE:0CDC (90 s)', flush=True)
    deadline=time.monotonic()+90
    while time.monotonic()<deadline:
        match=ports()
        if len(match)>1:
            raise SystemExit('Ambiguous port; stopped')
        if match:
            print('CDC port:',match[0],flush=True)
            sys.argv[1:]=match
            raise SystemExit(main())
        time.sleep(.1)
    raise SystemExit('No matching COM port observed')

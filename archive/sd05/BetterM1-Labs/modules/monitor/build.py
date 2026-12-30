"""MON-01: bounded status and logging over the existing hosted CDC session."""
from pathlib import Path
import sys

here = Path(__file__).resolve().parent
sys.path.insert(0, str(here.parent))
from usb_sdk import build
import check_active
import check_monitor


def telemetry(src, inc, flags):
    mon = build.active.YL / 'monitor'
    log = build.active.SDK / 'services/log'
    inc.extend([here, mon/'core', mon/'transport', mon/'diagnostics', log/'include'])
    src.extend([here/'telemetry.c', mon/'core/monitor.c', mon/'transport/yl_frame.c',
                mon/'diagnostics/yl_log_frame.c', log/'src/log.c'])
    flags.extend(['-DYL_TELEMETRY', '-DBETTERM1_LOG_CAPACITY=128u'])


if __name__ == '__main__':
    check_active.verify = check_monitor.verify
    build.main(telemetry, 'monitor')

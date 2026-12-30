# P1-A LOGGER (3.2-f2, offline candidate)

From the Labs root with a sibling BetterM1-SDK, GNU Arm Embedded (nano.specs),
Python and Unicorn:

```sh
python -B modules/p1a_logger/build.py
python -B modules/p1a_logger/check_logger.py
```

`out/LOGGER.ELF` is stripped; `out/LOGGER.debug.elf` supplies matching symbols
for simulation. The SDK startup calls `main(void)` with an 8 KiB task stack.
This build uses only Labs and SDK sources, including TinyUSB, EasyLogger and
newlib-nano. The local YILink v1 codec is copied from the pure transport files
in YILoader/monitor/transport. No loader service table, filesystem or SD writes.
The f2 adapter still requires the original task context, event queue, plug
notifications, ownership state, clocks and timing services. It retains the
image on failed controller stop, loss of ownership or failed clock release.
The session ends on unplug or the existing 120 s / poll limit. Zero return
means clean release, not proof that a PC received the records.

After DTR, an empty YILink HELLO receives `LOGGER` with the request sequence.
Only then does the foreground loop produce one EasyLogger line per available
frame, retaining the unaccepted suffix across zero/short writes. Complete
PINGs take priority and echo their payload. Repeated HELLO does not restart a
live stream. Reset/DTR loss clears pending application bytes and requires a
new HELLO. Session IDs count from 1 per ELF invocation, not across power cycles.

LOG sequences 1..1000 carry `I/LOGGER   session=1 seq=1\n` etc.; sequence
1001 reports `I/LOGGER   session=1 done=1000 dropped=0\n`. The drop count is
the SDK ring's, not a USB delivery counter. The test executes linked ARM code
with a mocked CDC boundary, checks exact bytes including CRC and guards heap
calls. Stack watermark is for that path only, not USB or OEM execution.
No hardware timing, power or watchdog behavior is inferred from this test.

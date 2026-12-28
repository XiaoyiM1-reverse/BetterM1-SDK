# EasyLogger upstream source

This directory carries the MIT-licensed EasyLogger upstream attribution for the BetterM1 logging adapter.

- Upstream: https://github.com/armink/EasyLogger
- Source revision: `05505ca80925e99b03cccfeb7866064922bee6d9`
- License: MIT (see `LICENSE`)

Only `easylogger/src/{elog.c,elog_utils.c}` and `easylogger/inc/{elog.h,elog_cfg.h}` are vendored (inc mapped to include). The SDK config takes precedence. The optional host target compiles upstream with libc; freestanding transport is separate.

SHA256 elog.c: `6858ef276c8e66fe0c621b04fbee51902f85a0831482e48e456f9d5f886d5e00` (verify against the upstream bytes before release).

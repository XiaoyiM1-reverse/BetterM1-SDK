# BetterM1::Log

Freestanding byte transport for bare-metal callers. The
adapter owns one `BETTERM1_LOG_CAPACITY` byte ring (default 256 bytes) and
never allocates, blocks, or calls libc. `betterm1_log_write` is the single
producer API; usable space is capacity minus one. Each write fits entirely or
is dropped and counted once. The sink must not reenter the API. The consumer calls `betterm1_log_drain`, which forwards contiguous
chunks to the configured sink. Integrators must serialize producer/consumer
access if they run concurrently; the intended deployment has one producer and
one foreground consumer.

API/link contract: include `betterm1/log.h`, link `BetterM1::Log`; no symbols
outside the C11 freestanding subset are required.

For hosted builds set `BETTERM1_LOG_HOST_EASYLOGGER=ON` and link
`BetterM1::EasyLogger` to compile the actual upstream formatter. Initialize
the ring before `elog_init`. This port assumes serialized calls; no ISR,
time source or thread identity. See `tests/test_easylogger.c`. The default
ARM library omits formatting. `BETTERM1_LOG_ARM_EASYLOGGER=ON` builds the
optional formatter archive; final consumers must supply libc including
snprintf/vsnprintf and string routines. Account for the selected libc,
stack and heap separately when sizing the target image.

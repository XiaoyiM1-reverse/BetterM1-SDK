# BetterM1::Log

Link `BetterM1::Log` and include `betterm1/log.h` for the freestanding ring.
The CMake cache setting `-DBETTERM1_LOG_CAPACITY=2048` selects a 2 KiB ring;
leave it empty for 256 bytes. It propagates to linked targets. Without CMake,
use the same macro in every translation unit. One byte is reserved: usable
space is 2047 or 255 bytes. Include at least 129 bytes for a full formatted
line. The 2 KiB setting sizes the ring, **not** the entire service.

## Serialized output

Use one foreground context. No ISR, concurrent calls, reentrancy, or retention
of callback pointers to queued data. `volatile` is not synchronization and the
EasyLogger lock hooks are empty. Reinitialization clears the queue and counters.

- `betterm1_log_write` copies a whole byte span or drops it. Insufficient space
  increments `betterm1_log_dropped()` once per write, modulo 2^32. Null or empty
  input is ignored. No allocation, libc, polling, or output on the write path.
- `betterm1_log_init(sink, ctx)` plus `betterm1_log_drain()` retains the original
  contract: the sink consumes each entire span synchronously. It can block if
  the supplied callback blocks. Without a sink this drain leaves data queued.
- For serial backpressure, initialize with `betterm1_log_init(NULL, NULL)` and
  call `betterm1_log_try_drain(tx_try, ctx, 32)` once per foreground turn.
  `tx_try` copies a prefix into available TX FIFO space and returns its length
  immediately, zero if busy. Only one contiguous span up to the budget is
  offered; a wrapped suffix waits for a later turn. A return larger than the
  offered span leaves the queue unchanged. No spin, retries, or UART driver
  are built in. A DMA driver must copy into its own storage before returning.

## Optional real EasyLogger formatter

Set `BETTERM1_LOG_HOST_EASYLOGGER=ON` on host or `BETTERM1_LOG_ARM_EASYLOGGER=ON`
when cross-compiling. Link `BetterM1::EasyLogger` and include
`betterm1/log_easylogger.h` and `betterm1/log.h`. Initialize the ring, then
`elog_init()`, set the desired `elog_set_fmt` per level, configure filters and
call `elog_set_output_enabled(true)`. For example:

```c
if (!betterm1_log_set_tag_level("sd", ELOG_LVL_WARN)) return false;
elog_info("sd", "filtered");
elog_warn("sd", "retry %d", 1);
```

The wrapper verifies upstream readback: two distinct rules, nonempty tags of
at most 16 bytes, `ELOG_FILTER_LVL_ALL` to remove. Use short tags on emission
too: upstream compares only the first 16 bytes. Tag limits do not raise the
compiled INFO ceiling or the global threshold. Formatted `elog_info` lines
truncate at 128 bytes including LF; truncation and filtering do not count as
queue drops. Formatting is synchronous; bound input lengths and format widths
separately. No thread identity or time source is supplied.

Only the ring is libc- and heap-independent. The formatter requires libc, including `vsnprintf`. Provide bounded heap/syscalls or a deliberate no-heap failure policy.

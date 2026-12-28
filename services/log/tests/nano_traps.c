/* Simulation only: a libc dependency is allowed, runtime syscalls are not.
 * Bind each symbol to a trap rather than accepting libnosys' unbounded sbrk. */
#define TRAP(name) void name(void) { __builtin_trap(); }
TRAP(_close)
TRAP(_exit)
TRAP(_fstat)
TRAP(_getpid)
TRAP(_isatty)
TRAP(_kill)
TRAP(_lseek)
TRAP(_read)
TRAP(_sbrk)
TRAP(_write)

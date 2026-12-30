"""Offline counter hypotheses; no MMIO, interrupts or firmware dependencies."""

from dataclasses import dataclass
from enum import Enum
from typing import Iterable, Iterator, Optional, Tuple


HZ = 12_000_000
PERIOD = 12_000_000  # nominal terminal register value, not established modulus
START = 8_512_286
LAST_ACCEPTED = 11_999_997
FAULT_READ = 1_117_854  # excludes initial counter read
EDGE = PERIOD - START


class Model(Enum):
    M0 = "strict modulo N"
    M1 = "inclusive 0..N"
    M2 = "hold N until ACK"
    M3 = "one-read transient N at wrap"


class Timer:
    """Advance in integer ticks; a read does not advance simulated wall time."""

    def __init__(self, model: Model, start: int = START, terminal: int = PERIOD):
        if not 0 <= start < terminal:
            raise ValueError("require 0 <= start < terminal")
        self.model = model
        self.terminal = terminal
        self.tick = 0
        self.count = start
        self.transient = False

    def advance_to(self, tick: int) -> None:
        dt = tick - self.tick
        if dt < 0:
            raise ValueError("time must not go backwards")
        if dt == 0:
            return
        self.tick = tick
        n = self.terminal
        total = self.count + dt
        if self.model is Model.M1:
            self.count = total % (n + 1)
        elif self.model is Model.M2:
            self.count = min(total, n)
        else:
            self.count = total % n
            self.transient = self.model is Model.M3 and self.count == 0

    def read(self, tick: int) -> int:
        self.advance_to(tick)
        if self.transient:
            self.transient = False
            return self.terminal
        return self.count

    def ack(self, tick: int) -> None:
        """An idealized event; its hardware pathway/timing are not implied."""
        self.advance_to(tick)
        if self.model is Model.M2 and self.count == self.terminal:
            self.count = 0


def package_e_schedule() -> Iterator[int]:
    """Synthetic interior: distribute 3/4-tick steps to hit known anchors."""
    span = LAST_ACCEPTED - START
    for poll in range(1, FAULT_READ):
        yield poll * span // (FAULT_READ - 1)
    yield EDGE


@dataclass(frozen=True)
class Limits:
    target: int = 120_000_000
    tick_cap: int = 120_120_000
    polls: int = 40_000_000
    stale: int = 256

    def __post_init__(self) -> None:
        if not 0 < self.target <= self.tick_cap or min(self.polls, self.stale) <= 0:
            raise ValueError("invalid measurement limits")


@dataclass(frozen=True)
class Result:
    status: str
    start: int
    last_accepted: Optional[int]
    sample: int
    ticks: int
    polls: int


def legacy_check(start: int, samples: Iterable[int], limits: Limits = Limits(),
                 *, period: int = PERIOD) -> Result:
    """Value/budget portion of the old sweep loop, in source branch order."""
    if period <= 0:
        raise ValueError("period must be positive")
    last = start if 0 <= start < period else None
    sample, polls, ticks, stale = start, 0, 0, 0
    if last is None:
        return Result("START", start, last, sample, ticks, polls)
    source = iter(samples)
    for polls in range(1, limits.polls + 1):
        try:
            sample = next(source)
        except StopIteration:
            return Result("INPUT_END", start, last, sample, ticks, polls - 1)
        if not 0 <= sample < period:
            status = "SAMPLE"
            break
        advance = (sample - last) % period
        if advance > period // 2 or (limits.target >= period and advance > 120_000):
            status = "BUDGET"
            break
        ticks += advance
        last = sample  # included in ticks, even if the following cap/stale check fails
        if ticks > limits.tick_cap:
            status = "BUDGET"
            break
        stale = 0 if advance else stale + 1
        if stale == limits.stale:
            status = "STALLED"
            break
        if ticks >= limits.target:
            status = "TARGET"
            break
    else:
        status = "POLL_LIMIT"
    return Result(status, start, last, sample, ticks, polls)


def replay(model: Model) -> Result:
    timer = Timer(model)
    start = timer.read(0)
    return legacy_check(start, (timer.read(tick) for tick in package_e_schedule()))


# R: counter read; A: simulated ACK. Offset is relative to first nominal edge.
Operation = Tuple[str, int]
PROBES = {
    "legacy anchors": (("R", -EDGE), ("R", -3), ("R", 0)),
    "miss edge": (("R", -1), ("R", 1), ("R", 3)),
    "edge then next tick": (("R", 0), ("R", 1)),
    "delayed ACK": (("R", 0), ("R", 3), ("A", 4), ("R", 4), ("R", 5)),
    "edge double-read": (("R", 0), ("R", 0), ("R", 3)),
}


def signature(model: Model, operations: Iterable[Operation], *, bias: int = 0,
              read_budget: int = 8, tick_budget: int = EDGE + 5) -> Tuple[int, ...]:
    """Evaluate an idealized schedule; bias shifts the entire schedule in time.

    Bounds are relative to START and use the model's independent tick axis.
    """
    if read_budget < 0 or tick_budget < 0:
        raise ValueError("invalid probe budget")
    timer = Timer(model)
    samples = []
    for action, offset in operations:
        tick = EDGE + offset + bias
        if tick > tick_budget:
            raise ValueError("probe tick budget exceeded")
        if action == "R":
            if len(samples) == read_budget:
                raise ValueError("probe read budget exceeded")
            samples.append(timer.read(tick))
        elif action == "A":
            timer.ack(tick)
        else:
            raise ValueError(f"unknown probe action: {action}")
    return tuple(samples)


def main() -> None:
    print(f"Package E: nominal N={PERIOD}, start={START}, accepted={LAST_ACCEPTED}")
    for model in Model:
        result = replay(model)
        print(f"{model.name}: {result.status:9} sample={result.sample:8} "
              f"accepted={result.last_accepted:8} ticks={result.ticks:7} polls={result.polls}")
    print(f"Nominal elapsed for accepted ticks: {(LAST_ACCEPTED - START) * 1000 / HZ:.3f} ms")
    for name, operations in PROBES.items():
        print(f"{name}: " + " | ".join(f"{m.name} {signature(m, operations)}" for m in Model))


if __name__ == "__main__":
    main()

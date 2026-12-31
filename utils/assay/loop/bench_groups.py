"""bench_groups — which claims of `loop bench` share an L3 cache, and what ran beside a run.

Why a claim takes a whole group
    Cores that share one L3 cache disturb each other, also when each thread has
    a core of its own.  On the bench VM, five cores that filled memory made one
    read of the L3 cache 20 times slower on a sixth core of their group, and
    five that only read the cache made it 4 times slower.  The same loads in the
    other group changed nothing.  A row of 6 ns took 210 ns beside such a load.
    No steal, no interrupt and no pause of the thread shows it.

The rule
    The cores of a host that share one L3 cache are one group, by the topology
    of sysfs (cache_groups() of assay.loop.bench).  A claim is alone by default
    (Share.ALONE):
      - A claim that fits in one group takes a group in which no other claim
        holds a core.
      - A larger claim takes as many whole groups as it needs, the largest
        first.
    It locks each reserved core of its groups and leaves the ones that it does
    not use idle.  A claim of an older tree locks only its own cores, and it can
    use cores of both groups.  A claim that is alone finds these locks, so it
    takes no group with such a claim and waits, and its own locks keep the older
    claims out.  The way back of a core that is out of the claims takes no core
    of a claim that is alone either.

    With --shared, a claim takes only the cores that it uses (Share.SHARED).
    Other claims with --shared then use the other cores of its groups.  This is
    for a trial, and for a program that only needs a core with no other thread.
    The record of such a run says so, its verdict gives no number of record, and
    no compare takes it.

    The compare of a landing (assay.loop.speed) takes each reserved core in one
    claim that is alone, and it gives parts of the claim to the benches of one
    turn (parts_of()).  Those benches run at the same time and share the caches
    with each other (Share.TURN), and no other claim runs beside them.

A run across groups
    Two threads of a run in two groups share no L3 cache, so each line that goes
    from one to the other takes a longer way.  A row with its writer in one group
    and its readers in the other was 17 % slower than with all of them in one.
    So the command prints for such a run which slots stand in which group, and
    the record holds it (spread_of() of assay.loop.bench).  Slot 0 is the
    measuring thread.  The source of a bench tells what the thread of each other
    slot does, and a command places its threads itself.

What ran beside a run
    The record of a run holds each run and each claim that used a core of its
    groups at the same time (beside()), so a person can judge an old number:
      - The runs that ended while the run ran, from their own records.
      - The claims that still hold a core, from the text in the file of the lock
        of the core.  A claim writes that text when it takes the core.  A claim
        of an older tree writes none, and its line says so.

`guard selftest tests.loop.test_bench_groups` does a test of the module.
"""

import enum
import fcntl
import os
from collections.abc import Collection, Iterable, Sequence
from pathlib import Path

from assay.loop import bench_record

Groups = tuple[tuple[int, ...], ...]


class Share(enum.Enum):
    """Who can use the other cores of the L3 groups of a run (the rule)."""

    ALONE = "alone"
    SHARED = bench_record.SHARE_SHARED
    TURN = "turn"


def listed(cores: Iterable[int]) -> str:
    """Return cores as a text such as "cpu224,226"."""
    return f"cpu{','.join(str(core) for core in sorted(cores))}"


def fence_of(pool: Collection[int], whole: Groups) -> tuple[int, ...]:
    """Return each reserved core of the groups that hold a core of the pool, sorted (the rule).

    Args:
        pool: The cores that a claim can use
        whole: The groups of each reserved core, also of the cores that are out of the claims
    """
    return tuple(sorted(core for group in whole if set(group).intersection(pool) for core in group))


def alone_pools(groups: Groups, count: int, lost: Collection[int]) -> tuple[Groups, bool]:
    """Return the pools in which a claim that is alone tries its cores, and True when a pool spans groups (the rule).

    A claim that fits in one group has one pool for each group with enough cores whose probes passed.  A larger one has
    one pool: the fewest groups that hold enough such cores, the largest first and equal ones in their order.  No pool
    fits a claim larger than all these cores.  Complexity: O(n log n) in the cores.
    """
    clean = tuple(tuple(core for core in group if core not in lost) for group in groups)
    fitting = tuple(group for group in clean if len(group) >= count)
    if fitting:
        return fitting, False
    spanned: tuple[int, ...] = ()
    for group in sorted(clean, key=len, reverse=True):
        spanned += group
        if len(spanned) >= count:
            return (spanned,), True
    return (), True


def parts_of(counts: Sequence[int], order: Sequence[int], whole: Groups) -> list[tuple[int, ...] | None]:
    """Return the cores of each bench of one turn, out of the cores of one claim (the rule).

    The largest bench takes its cores first.  A bench takes them in the group with the fewest free cores that hold it,
    so a large one still finds room, and else across the groups, the one with the most free cores first.  The cores of
    a group go out in the order of the claim.  None stands for a bench that finds too few free cores.

    Args:
        counts: The count of the cores of each bench
        order: The cores of the claim, the quietest first
        whole: The groups of each reserved core

    Complexity: O(b * g) for b benches and g groups, plus the sort of the benches.
    """
    free = [[core for core in order if core in group] for group in whole]
    parts: list[tuple[int, ...] | None] = [None] * len(counts)
    for place in sorted(range(len(counts)), key=lambda place: -counts[place]):
        count = counts[place]
        if sum(len(group) for group in free) < count:
            continue
        fitting = [group for group in free if len(group) >= count]
        taken: list[int] = []
        for group in [min(fitting, key=len)] if fitting else sorted(free, key=len, reverse=True):
            part = group[: count - len(taken)]
            del group[: len(part)]
            taken += part
        parts[place] = tuple(taken)
    return parts


def wanted_text(count: int, share: Share) -> str:
    """Return what a claim waits for, such as "2 cores in an L3 group with no other claim"."""
    where = "beside other shared claims" if share is Share.SHARED else "in L3 groups with no other claim"
    return f"{bench_record.counted(count, 'core')} {where}"


def holder_text(cores: Iterable[int], share: Share, words: str) -> str:
    """Return the text of a claim for the files of its locks: its process, its cores, its share and what it runs."""
    return f"pid {os.getpid()} with {listed(cores)}, {share.value}: {words}"


def write_holder(descriptor: int, text: str) -> None:
    """Write the text of a claim into the file of a lock that the claim holds."""
    os.ftruncate(descriptor, 0)
    os.write(descriptor, f"{text}\n".encode())


def holders_beside(directory: Path, cores: Iterable[int]) -> list[str]:
    """Return the text of each claim that holds one of the cores, each one time, in the order of the cores (what ran
    beside a run).

    The caller gives no core of its own claim.  Complexity: one open file for each core.
    """
    found: dict[str, list[int]] = {}
    for core in sorted(cores):
        try:
            descriptor = os.open(directory / f"cpu{core}.lock", os.O_RDONLY | os.O_CLOEXEC)
        except FileNotFoundError:
            continue
        try:
            fcntl.flock(descriptor, fcntl.LOCK_SH | fcntl.LOCK_NB)
        except BlockingIOError:
            text = os.read(descriptor, 4096).decode("utf-8", "replace").strip()
            found.setdefault(text, []).append(core)
        finally:
            os.close(descriptor)
    return [f"{text or f'a claim of an older tree with {listed(held)}'}, still running" for text, held in found.items()]


def runs_beside(directory: Path, cores: Collection[int], host: str, started: float) -> list[str]:
    """Return a text for each recorded run of the host that ended after `started` and used one of the cores (what ran
    beside a run).

    Each such run overlaps a run that began at `started` and ends now.  Complexity: one stat for each record, and one
    read for each record of the time of the run.
    """
    found: list[str] = []
    for path in sorted(directory.glob("*.json")):
        try:
            if path.stat().st_mtime < started:
                continue
            record = bench_record.read_record(str(path))
        except OSError, bench_record.RecordError:
            continue
        if record.host == host and set(record.cores).intersection(cores):
            share = record.share or "of an older tree"
            found.append(f"{record.target} with {listed(record.cores)}, {share}: {record.run}")
    return found


def beside(
    locks: Path | None, records: Path, own: Collection[int], group_cores: Collection[int], started: float
) -> tuple[str, ...]:
    """Return a text for each run and each claim that used a core of the L3 groups of a run while it ran (what ran
    beside a run).

    Args:
        locks: The directory of the locks of the cores, or None to read no lock
        records: The directory of the records of the runs, with no record of this run yet
        own: Each core that the claim of the run holds, also the idle ones
        group_cores: Each reserved core of the L3 groups of the run
        started: The time at which the run began, in seconds since the epoch
    """
    others = set(group_cores).difference(own)
    held = holders_beside(locks, others) if locks is not None else []
    return (*runs_beside(records, others, bench_record.host_name(), started), *held)

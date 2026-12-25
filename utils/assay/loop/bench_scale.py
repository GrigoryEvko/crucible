"""bench_scale — the CPUs and the marks of a run of a bench on most CPUs of the host (`loop bench --scale`).

CPUs
    The reserved cores of a host are too few for a row of many threads, so a
    scale run takes the CPUs that the host does not reserve.  It runs in a
    quiet window of the host (quiet_window() of assay.loop.heavy), because
    those CPUs have no fence.

    scale_order() gives the CPUs of a run, slot 0 first.  The first CPU of
    each core comes first, in ascending order, and then the second CPU of each
    core.  So a run of at most as many threads as cores puts one thread on
    each core.  Linux gives adjacent numbers to the CPUs of one L3 group and
    of one node, so the slots fill one group and one node before the next.
    The harness gives a run with no isolated CPU the same order (the spread of
    a run of bench/bench_harness.h).

    The CPUs that share an L3 cache with cpu0 stay free.  They run the
    interrupts, the kernel threads and this command, and no thread of the bench
    shares a cache with them.  On a host with one L3 group, only the core of
    cpu0 stays free.

Marks
    The hypervisor takes a short time from some CPU in nearly each second, so
    a run of 192 CPUs is never free of steal.  The judgment of a run on some
    quiet cores drops a report when one core loses 0.1 ms.  That rule would
    drop each row of a scale run.

    scale_judgment() drops no row.  It gives each row its share of steal: the
    steal of the CPUs over their time.  A row above MARK_PCT carries a mark
    with its share, and so does a row that a pause or the windows of the
    harness would drop.  A row reads the steal of each CPU of the run over its
    own loop.  When it read fewer CPUs than the run has, its share is the larger
    of its own share and the share of the whole run, which holds each CPU.

    A busy host stays a reason that the run does not count, because no fence
    keeps other processes off the CPUs.

Foreign time
    The steal does not show a process of the guest itself on a CPU of the run,
    and the share of the other processes of the whole host hides one busy CPU
    among many.  So watched_host() reads the CPU time of each thread of the
    host each WATCH_PERIOD_S seconds while a program runs.  A thread is foreign
    when it is no thread of this command or of a descendant of it.  A kernel
    thread also works for the program, so it does not count.

    The time that a foreign thread used between two reads counts for the CPU of
    the second read.  So a thread that moves can count for a wrong CPU.  The time
    of a thread after its last read does not count, so the watch misses a
    process that starts and ends between two reads.  One read takes about 0.1 s
    for 1000 threads.  The watch is for a process that stays, and the quiet
    window keeps the short ones of a build away.

    A run does not count when foreign threads used more than FOREIGN_PCT of the
    time of one of its CPUs, and at least FOREIGN_LEAST_S.  Such a time on the
    sibling of a CPU of the run is a note: the two share a core, and a host with
    users always has some process on some sibling.

`guard selftest tests.loop.test_bench_scale` does a test of the module.
"""

import contextlib
import os
import threading
from collections import Counter
from collections.abc import Callable, Iterator, Mapping, Sequence
from dataclasses import dataclass
from pathlib import Path

from assay.loop import bench_record, heavy
from assay.readers import bench as bench_reader

PERCENT = 100.0
NS_PER_MS = 1e6
MS_PER_S = 1000.0
# The share of steal in percent above which a row carries a mark: the share by which a claim of `loop bench` still
# admits a core (the marks).
MARK_PCT = bench_record.CLAIM_SHARE_PCT
# The most time in seconds of the runs of one scale command in its window.  The other heavy jobs of the host wait for
# that time.
LIMIT_S = 900.0
# The seconds between two reads of the threads of the host, and the share of one CPU in percent and the least time in
# seconds above which the foreign threads refuse a run (the foreign time).
WATCH_PERIOD_S = 0.25
FOREIGN_PCT = 1.0
FOREIGN_LEAST_S = 0.05
PROC_ROOT = Path("/proc")
# The seconds of one tick of the CPU times of a thread, and the bit of its flags that names a kernel thread
# (PF_KTHREAD of include/linux/sched.h).
TICK_S = 1.0 / os.sysconf("SC_CLK_TCK")
KERNEL_THREAD_FLAG = 0x00200000


class ScaleError(Exception):
    """The host has too few CPUs for a scale run, or the command line of a scale run does not read."""


@dataclass(frozen=True, slots=True)
class ScaleRequest:
    """The command line of a scale run.

    `count` is the count of the CPUs.  `command` holds the words of the form --command, and it is empty for the form of
    the targets.  `runs` is the count of the runs of each target.  `bounds` holds the two bounds of the window, and
    `limit_s` the most time of all runs in it.  `rows` holds the words of --rows: each target runs one time for each of
    them, with the word as its last argument, so each has a record of its own.
    """

    count: int
    targets: tuple[str, ...]
    words: tuple[str, ...]
    is_command: bool = False
    should_build: bool = True
    runs: int = 1
    bounds: heavy.WindowBounds = heavy.WINDOW_BOUNDS
    limit_s: float = LIMIT_S
    rows: tuple[str, ...] = ()


@dataclass(frozen=True, slots=True)
class RowSteal:
    """The steal of one row of a scale run: its share in percent, and the CPUs that the row read over its own loop."""

    name: str
    share_pct: float
    read_cpus: int


def positive(text: str, option: str) -> float:
    """Return a number above 0 of an option.

    Raises:
        ScaleError: If the text is no number above 0
    """
    try:
        value = float(text)
    except ValueError:
        value = 0.0
    if not 0.0 < value < float("inf"):
        raise ScaleError(f"{option} takes a number above 0, and it got {text!r}")
    return value


def positive_count(text: str, option: str) -> int:
    """Return a whole number of at least one of an option.

    Raises:
        ScaleError: If the text is no such number
    """
    if not text.isdigit() or int(text) < 1:
        raise ScaleError(f"{option} takes a whole number of at least one, and it got {text!r}")
    return int(text)


def parse_scale(argv: Sequence[str]) -> ScaleRequest:
    """Read the words after `loop bench --scale`: the count, the options, the targets and the words after --.

    Raises:
        ScaleError: If the count or a value of an option does not read, if an option is unknown, or if the form
            --command has a target, a list of rows or no word, or the form of the targets has no target
    """
    before, words = (
        (list(argv[: argv.index("--")]), tuple(argv[argv.index("--") + 1 :])) if "--" in argv else (list(argv), ())
    )
    if not before:
        raise ScaleError("--scale takes the count of the CPUs")
    count = positive_count(before[0], "--scale")
    is_command, should_build, runs = False, True, 1
    wait_s, drain_s, limit_s = heavy.WINDOW_WAIT_S, heavy.WINDOW_DRAIN_S, LIMIT_S
    targets: list[str] = []
    rows: tuple[str, ...] = ()
    rest = iter(before[1:])
    for word in rest:
        match word:
            case "--command":
                is_command = True
            case "--no-build":
                should_build = False
            case "--runs":
                runs = positive_count(next(rest, ""), word)
            case "--rows":
                rows = tuple(next(rest, "").split(","))
                if not all(rows):
                    raise ScaleError("--rows takes the names of some rows with a comma between two of them")
            case "--wait":
                wait_s = positive(next(rest, ""), word)
            case "--drain":
                drain_s = positive(next(rest, ""), word)
            case "--limit":
                limit_s = positive(next(rest, ""), word)
            case _ if word.startswith("-"):
                raise ScaleError(f"unknown option of --scale: {word}")
            case _:
                targets.append(word)
    if is_command and (targets or rows or not words):
        raise ScaleError("--scale N --command takes no target and no --rows, and it runs the words after --")
    if not is_command and not targets:
        raise ScaleError("--scale N takes at least one bench target, or --command -- WORD...")
    bounds = heavy.WindowBounds(wait_s, drain_s)
    return ScaleRequest(count, tuple(targets), words, is_command, should_build, runs, bounds, limit_s, rows)


def housekeeping_cpus(caches: Mapping[int, Sequence[int]], siblings: Mapping[int, Sequence[int]]) -> frozenset[int]:
    """Return the CPUs that stay free: the CPUs that share an L3 cache with cpu0, or its core on a host of one group.

    `caches` and `siblings` map each CPU to the CPUs of its L3 group and of its core.  A CPU with no entry is alone.
    """
    group = frozenset(caches.get(0, ())) | {0}
    return group if any(cpu not in group for cpu in caches) else frozenset(siblings.get(0, ())) | {0}


def scale_order(
    count: int, usable: Sequence[int], caches: Mapping[int, Sequence[int]], siblings: Mapping[int, Sequence[int]]
) -> tuple[int, ...]:
    """Return the CPUs of a scale run of `count` threads, slot 0 first (the CPUs).

    Args:
        count: The count of the threads
        usable: The CPUs that the process can use and that the host does not reserve
        caches: The CPUs of the L3 group of each CPU
        siblings: The CPUs of the core of each CPU

    Complexity: O(n log n) in the CPUs, times the CPUs of a core.

    Raises:
        ScaleError: If the host has fewer CPUs than threads
    """
    free = frozenset(usable) - housekeeping_cpus(caches, siblings)

    def rank_of(cpu: int) -> int:
        """Return the count of the free CPUs of the core of a CPU with a lower number."""
        return sum(1 for sibling in siblings.get(cpu, ()) if sibling < cpu and sibling in free)

    ordered = sorted(free, key=lambda cpu: (rank_of(cpu), cpu))
    if count > len(ordered):
        raise ScaleError(
            f"a scale run of {count} threads is larger than the {len(ordered)} CPUs that the host does not reserve and "
            "that are not kept free for the kernel"
        )
    return tuple(ordered[:count])


@dataclass(frozen=True, slots=True)
class ThreadTime:
    """One thread at one read: its name, its process, the parent of that process, its CPU ticks and its last CPU."""

    name: str
    process: int
    parent: int
    ticks: int
    cpu: int


# A read of the threads of the host, by the number of the thread.
type HostRead = Callable[[], Mapping[int, ThreadTime]]


def thread_time(process: int, text: str) -> ThreadTime | None:
    """Return the thread of the text of its file stat, or None for a kernel thread and for a text that is cut."""
    head, _, rest = text.rpartition(")")
    fields = rest.split()
    if len(fields) < 37 or int(fields[6]) & KERNEL_THREAD_FLAG:
        return None
    return ThreadTime(
        head.partition("(")[2], process, int(fields[1]), int(fields[11]) + int(fields[12]), int(fields[36])
    )


def read_threads(proc_root: Path = PROC_ROOT) -> dict[int, ThreadTime]:
    """Return each thread of the host that is no kernel thread, by its thread number.

    A kernel thread is a process of one thread, and its own file stat has its flag.  So the function lists no thread of
    it.  Most processes of a host of many CPUs are kernel threads.

    Complexity: one read of a file for each process, and one for each thread of a user process.
    """
    threads: dict[int, ThreadTime] = {}
    for process in proc_root.iterdir():
        if not process.name.isdigit():
            continue
        # A process or a thread can end between two steps of the read.
        with contextlib.suppress(OSError):
            leader = (process / "stat").read_text(encoding="utf-8", errors="replace")
            if thread_time(int(process.name), leader) is None:
                continue
            for task in (process / "task").iterdir():
                with contextlib.suppress(OSError):
                    text = (task / "stat").read_text(encoding="utf-8", errors="replace")
                    if (found := thread_time(int(process.name), text)) is not None:
                        threads[int(task.name)] = found
    return threads


def family_of(root: int, threads: Mapping[int, ThreadTime]) -> frozenset[int]:
    """Return the process `root` and each descendant of it among the threads.  Complexity: linear in the threads, for
    each generation."""
    parents = {thread.process: thread.parent for thread in threads.values()}
    family = {root}
    while grown := {process for process, parent in parents.items() if parent in family} - family:
        family |= grown
    return frozenset(family)


class ForeignTime:
    """The CPU time in seconds of the foreign threads on each CPU, by the name of the thread (the foreign time)."""

    __slots__ = ("by_cpu", "last")

    def __init__(self, first: Mapping[int, ThreadTime]) -> None:
        """Start with the threads of the first read, whose time so far does not count."""
        self.last = first
        self.by_cpu: dict[int, Counter[str]] = {}

    def note(self, threads: Mapping[int, ThreadTime], own: frozenset[int]) -> None:
        """Add the time of each foreign thread since the last read.  A thread that is new counts from its start."""
        for number, thread in threads.items():
            before = self.last.get(number)
            grown = thread.ticks - (before.ticks if before is not None else 0)
            if grown > 0 and thread.process not in own:
                self.by_cpu.setdefault(thread.cpu, Counter())[thread.name] += grown
        self.last = threads

    def seconds(self, cpu: int) -> float:
        """Return the foreign time on one CPU in seconds."""
        return sum(self.by_cpu.get(cpu, Counter()).values()) * TICK_S

    def told(self, cpu: int, wall_s: float) -> str:
        """Return the foreign time of one CPU as a text: its share and the threads with the most time."""
        names = ", ".join(
            f"{name} {ticks * TICK_S:.2f} s" for name, ticks in self.by_cpu.get(cpu, Counter()).most_common(3)
        )
        return f"{PERCENT * self.seconds(cpu) / wall_s:.2f} % of cpu{cpu} ({names})"

    def above(self, cpus: Sequence[int], wall_s: float) -> tuple[int, ...]:
        """Return the CPUs whose foreign time refuses a run of `wall_s` seconds, the largest time first."""
        bound_s = max(FOREIGN_LEAST_S, wall_s * FOREIGN_PCT / PERCENT)
        return tuple(sorted((cpu for cpu in cpus if self.seconds(cpu) > bound_s), key=lambda cpu: -self.seconds(cpu)))


@contextlib.contextmanager
def watched_host(read: HostRead = read_threads, period_s: float = WATCH_PERIOD_S) -> Iterator[ForeignTime]:
    """Read the threads of the host for the block, and give their foreign time, which is whole after the block.

    A thread of this process does the reads.  The end of the block stops it and does one last read.
    """
    foreign = ForeignTime(read())
    stop = threading.Event()

    def note_once() -> None:
        """Do one read, and add its foreign time."""
        threads = read()
        foreign.note(threads, family_of(os.getpid(), threads))

    def watch() -> None:
        """Do a read in each period until the end of the block."""
        while not stop.wait(period_s):
            note_once()

    watcher = threading.Thread(target=watch, name="foreign-time", daemon=True)
    watcher.start()
    try:
        yield foreign
    finally:
        stop.set()
        watcher.join()
        note_once()


@contextlib.contextmanager
def kept_on(cpus: frozenset[int]) -> Iterator[None]:
    """Keep this thread, and each thread and child that it starts, on some CPUs for the block (the CPUs).

    The program of a run gets its own CPUs from taskset.  When this process can use none of the CPUs, nothing changes.
    """
    before = os.sched_getaffinity(0)
    if not cpus & before:
        yield
        return
    os.sched_setaffinity(0, cpus & before)
    try:
        yield
    finally:
        os.sched_setaffinity(0, before)


def run_share_pct(stolen: Mapping[int, float], wall_s: float) -> float:
    """Return the steal of the CPUs of a run in ms as a share of their time in percent, or 0 for a run of no time."""
    whole_ms = len(stolen) * wall_s * MS_PER_S
    return PERCENT * sum(stolen.values()) / whole_ms if whole_ms > 0 else 0.0


def own_steal(report: bench_reader.Report) -> RowSteal:
    """Return the steal that a report read over its own loop, by the steal clock or by the ticks (the marks).

    A report that read no CPU gives a share of 0 and a count of 0.
    """
    if report.steal_source == bench_record.SOURCE_CLOCK:
        lost_ns, cpus = report.clock_steal_ns, report.clock_steal_cores
    else:
        lost_ns, cpus = report.steal_ticks * bench_record.TICK_MS * NS_PER_MS, report.steal_cores
    whole_ns = cpus * report.wall_ns
    return RowSteal(report.name, PERCENT * lost_ns / whole_ns if whole_ns > 0 else 0.0, int(cpus))


def row_steals(
    reports: Sequence[bench_reader.Report], stolen: Mapping[int, float], wall_s: float
) -> tuple[RowSteal, ...]:
    """Return the steal of each row of a run.  A row that read fewer CPUs than the run has takes the larger of its own
    share and the share of the run (the marks)."""
    whole_pct = run_share_pct(stolen, wall_s)
    own = [own_steal(report) for report in reports]
    return tuple(
        row if row.read_cpus >= len(stolen) else RowSteal(row.name, max(row.share_pct, whole_pct), row.read_cpus)
        for row in own
    )


def told_foreign(foreign: ForeignTime, cpus: Sequence[int], wall_s: float) -> str:
    """Return the text of the CPUs of a list whose foreign time is above the bound, at most three, or an empty text."""
    above = foreign.above(cpus, wall_s)
    more = f", and {len(above) - 3} more CPUs" if len(above) > 3 else ""
    return ", ".join(foreign.told(cpu, wall_s) for cpu in above[:3]) + more


def scale_judgment(
    status: int | None,
    found: Sequence[bench_reader.Report] | str | None,
    stolen: Mapping[int, float],
    others_pct: float | None,
    wall_s: float,
    foreign: ForeignTime,
    siblings: Mapping[int, Sequence[int]],
) -> bench_record.Judgment:
    """Return the judgment of one scale run: its reasons, its notes and the marks of its rows (the marks).

    Args:
        status: The exit of the program, or None for a run past its time limit
        found: The reports of the JSON tail, None for a program with no tail, or the error of a tail that does not read
        stolen: The steal time of each CPU of the run in ms
        others_pct: The share of the other processes of the host in percent, or None when the host gives none
        wall_s: The wall time of the run in seconds
        foreign: The foreign time of the CPUs of the host in the run
        siblings: The CPUs of the core of each CPU of the run
    """
    base = bench_record.judgment_of(status, found, None, others_pct)
    reasons = base.reasons if stolen else (*base.reasons, "the host gave no steal of the CPUs of the run")
    if on_run := told_foreign(foreign, tuple(siblings), wall_s):
        reasons = (*reasons, f"foreign processes used more than {FOREIGN_PCT:g} % of a CPU of the run: {on_run}")
    beside = sorted({cpu for core in siblings.values() for cpu in core} - set(siblings))
    notes = base.notes
    if on_sibling := told_foreign(foreign, beside, wall_s):
        notes = (*notes, f"foreign processes used a sibling of a CPU of the run: {on_sibling}")
    reports = () if found is None or isinstance(found, str) else tuple(found)
    marks: dict[str, str] = {}
    for report, row in zip(reports, row_steals(reports, stolen, wall_s), strict=True):
        told = []
        if row.share_pct > MARK_PCT:
            told.append(f"the hypervisor took {row.share_pct:.3f} % of its CPU time, more than {MARK_PCT:g} %")
        # A drop for steal hides a pause of the same report, so the pause comes from the report itself.
        kind = bench_record.DROP_PAUSE if report.is_paused and not report.is_window_judged else base.drops.get(row.name)
        if kind in (bench_record.DROP_PAUSE, bench_record.DROP_WINDOWS):
            told.append(bench_record.loss_text(kind, bench_record.report_fields(report)))
        if told:
            marks[row.name] = ", and ".join(told)
    return bench_record.Judgment(reasons, notes, {}, marks)


def foreign_line(foreign: ForeignTime, cpus: Sequence[int], wall_s: float) -> str:
    """Return the line of the CPU of a run with the most foreign time."""
    worst = max(cpus, key=foreign.seconds)
    if foreign.seconds(worst) == 0:
        return f"foreign time: none on the {len(cpus)} CPUs of the run"
    return f"foreign time: at most {foreign.told(worst, wall_s)}, the most of the {len(cpus)} CPUs of the run"


def scale_lines(
    reports: Sequence[bench_reader.Report], stolen: Mapping[int, float], wall_s: float, marks: Mapping[str, str]
) -> list[str]:
    """Return the lines of the steal of a scale run: one for the run with its worst CPU, and one for each row."""
    if not stolen:
        return ["steal: the host gave no steal of the CPUs of the run"]
    worst = max(stolen, key=lambda cpu: (stolen[cpu], -cpu))
    worst_pct = run_share_pct({worst: stolen[worst]}, wall_s)
    whole = (
        f"steal: {run_share_pct(stolen, wall_s):.3f} % of the time of {len(stolen)} CPUs in {wall_s:.1f} s, and the most "
        f"on cpu{worst}, {stolen[worst]:.3f} ms, {worst_pct:.3f} %"
    )
    lines = [whole]
    for row in row_steals(reports, stolen, wall_s):
        mark = f"  MARK: {marks[row.name]}" if row.name in marks else ""
        lines.append(
            f"  {row.name}: steal {row.share_pct:.3f} %, {row.read_cpus} of {len(stolen)} CPUs read in its loop{mark}"
        )
    return lines

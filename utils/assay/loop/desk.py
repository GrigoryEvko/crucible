"""desk — give the places of one or two hosts to the compiles of a gate, by the cost that each compile had the last time.

The near process of the farm (assay.loop.farm) asks the desk for a place for each compile of each build.

Costs
    The desk keeps the peak memory and the CPU time of each compile (Costs).  Between two sessions, the database of the
    gate keeps them (job_costs() of assay.loop.database).  A compile that the desk does not know counts with the cost
    of its neighbors: USUAL_PART of the known compiles of its folder cost at most that much (usual_costs()).  It counts
    with UNKNOWN_PEAK_MB and UNKNOWN_CPU_S at least, also in a folder with no known compile.  A compile that starts too
    early holds a place, and one that starts too late holds the end of the round.  The first round after a split of two
    benches on 2026-12-26 had 15 such units.  Each one counted with 60 s and needed up to 137 s.

Memory
    A host takes a compile while the sum of the peaks there stays below its budget (Seats).  A compile with a peak
    above LARGE_MB is a large one.  The large compiles share one half of the budget and the small ones the other half.
    Each build starts its longest compiles first, and these need the most memory.  In a round of the gate on one host
    on 2026-12-26 with one budget for all, 107 of them held 126 GB, and half of the CPUs were idle.  With two halves,
    small compiles use the CPUs beside the large ones.

    A build has small compiles left after its large ones, or the reverse.  When no compile of one size waits and none
    asked in the last QUIET_S seconds, the other size can use the whole budget.  The first seconds of a session do not
    count, because each build then offers only its large compiles.

    The budget of a host is PEAK_PART times the memory that was free there at the start.  The compiles of a host held
    40 % to 80 % of the sum of their peaks in the rounds of that day, because each one is at its peak for a short time.
    But the compiles that start at the same moment reach their peaks together.  In one of the rounds, they held 95 % of
    the memory limit after 80 s, and the kernel then slowed each of them down.  So a host also takes no compile while
    its free memory is less than SPARE_PART of the memory that was free at the start.  The compiles that run need that
    part to grow.

    Other work of the far host can hold memory at the start and give it back later, and it can take memory later.  So
    the budget and the spare part of the far host follow its memory at each look (Seats.follow()).  The memory that a
    session can use is the free one and the one that its own processes hold.  With no other work, the sum stays that of
    the start.  In a round of 2026-12-28, other builds held memory of the far host for the first minute only, but its
    budget came from the start of the session.  It then held 180 to 200 compiles for four minutes, with 30 idle CPUs
    and 2,000 compiles that waited.

    On the near host, the tests need memory too, and their leases reserve it (assay.loop.heavy).  The compiles there
    get at most what these reservations leave (Seats.shared_mb).  A read of the free memory is not enough, because the
    tests and the compiles that start in the same seconds see the same free memory.  In a full round on 2026-12-27, the
    builds ended together, and 100 GB were free.  The tests then reserved 92 GB in ten seconds, and the desk filled its
    whole budget with fixtures beside them.  The two passed the memory limit of the host, and the round stood still for
    ten minutes.

Order
    A place goes to the compile with the longest way to the end of the round, so the round does not wait for work that
    started late.  That way is the time of the compile and of the steps after its build, such as the tests (TAIL_S).
    With the time of the compile alone, each build ended at the same moment, and the CPUs were idle during the tests.
    The number of the build of ALWAYS is less than its real tail, because the longest unit of that build ends 80 s after
    the others.  With the real one, thirty units of the benches with 80 s to 160 s started too late, and the round
    waited 60 s for them.
    The parse builds have no tests, so their compiles come last and use the CPUs beside the tests of the others.  The
    fixtures compile beside the builds (assay.loop.fixture.ahead).  Only their short tests and a last check come after
    them, so they stand between the builds with tests and the parse builds.  The far host gets a compile first, because
    only the near host can do the other steps.

Priority
    A compile runs with the nice value COMPILE_NICE.  The compiles fill each CPU for most of a round, and the length of
    the round comes from steps with one thread, such as the selection of the tests.  On 2026-12-26, such a step took
    5.1 to 9.6 s beside 320 processes of its own priority, and 4.4 to 5.2 s beside 320 processes with the nice value 10.

    A compile with more than LONG_S of CPU time is such a step too, so it keeps the usual priority.  On that day, one
    test unit needed 201 s of CPU time and took 257 s, and each test of its build waited for it.

Other work
    Only the near host can run the links, the checks and most of the tests.  So each task of that host which can run
    and is no compile of the desk takes one place there, apart from LEAST_PART of the places.  A compile then waits for
    a place of the far host, or for the end of that work.  On 2026-12-26, the desk gave out each place of the near host beside
    300 to 900 tasks of the tests.  The compiles there got little CPU time, a test took twice its time, and one half of
    the CPUs of the far host had no work for 90 s.

    A step of tests also needs memory before it can start its tasks, and the compiles of the near host hold it.  So
    while such a step waits for slots, the near host gives compiles only LEAST_PART of its places (Near.other_work() of
    assay.loop.farm_near).  In a different round of that day, four such steps had 1 to 48 slots for 80 s beside 200
    compiles.  The far host then had no work for the last 80 s of the round, and the near host still ran the tests.

    A step that asks for one more slot and gets it does not wait.  At the end of a round, some small steps ask by turns.
    With each ask as a wait, 200 CPUs of the near host had no work for 14 s beside 430 compiles (heavy.Starved).

Tests
    A test whose program the build made can run on each host (the tests of assay.loop.farm).  ctest starts the longest
    tests first and gives each one a slot, so no test waits at the desk.  A test goes to the far host when no compile
    waits for that host and when the part of its places in use is not larger than that of the near host
    (Desk.takes_test()).  So the two hosts take the tests from one sequence, the longest one first, and they end at
    about the same time.

Queues
    The compiles wait in four queues: the small and the large ones, and for each size the ones that must stay on the
    near host.  A free place looks only at the first compile of each queue.  So a start or an end costs the same with
    ten compiles that wait and with thousands.  On 2026-12-26, the desk went through one list of more than 1,000
    compiles at each start and each end.  Its one thread was then busy all the time, and up to 89 % of the CPUs of the
    far host were idle.

    The first compile of a queue can need more memory than one compile that ends gives back.  The desk then keeps that
    memory free until the first one fits.  When a smaller compile behind it took the memory, the compile with the
    longest way could wait until its queue was empty, and the round then waited for it.  The two queues of one size share
    the memory, so on the near host only the first compile of both can start.

Wait
    A compile that waits holds a slot of its build, and then the build offers no other compile.  So the desk tells each
    large compile that waits to lend its slot (the slots of assay.loop.farm).  Each build then offers its small units
    too, and they use the CPUs while the large ones wait for memory.  A gate has about 600 large compiles.

    Of the small ones, MOST_LENT of each build lend their slots.  A small one waits only while the CPUs of the hosts
    have work, and a build can have thousands of them.
"""

import asyncio
import bisect
import contextlib
import marshal
import math
import os
import time
from collections import Counter
from collections.abc import AsyncIterator, Callable, Iterator, Mapping
from typing import Any

# The least peak in MB and the least CPU time in seconds of a compile that the desk does not know, and the part of the
# known compiles of its folder that cost at most what it counts with (the costs).
UNKNOWN_PEAK_MB = 1300
UNKNOWN_CPU_S = 60.0
USUAL_PART = 0.9
# The folder of CMake between the folder of a target and its outputs.
TARGETS_FOLDER = "/CMakeFiles/"
# The peak in MB above which a compile is a large one (the memory).
LARGE_MB = 800
# The sum of the peaks for each MB of the free memory of a host (the memory).
PEAK_PART = 1.2
# The part of the free memory of a host at the start below which no compile starts there, and the least time in seconds
# between two reads of the free memory (the memory).
SPARE_PART = 0.25
READ_S = 0.25
# The seconds with no ask of one size after which the other size can use the whole budget (the memory).
QUIET_S = 10.0
# The most compiles on a host for each of its CPUs.  Some of them wait for their files.
PLACES_PER_CPU = 1.2
# The nice value of a compile, and the CPU time in seconds above which a compile gets the value 0 (the priority).  A
# compile that the desk does not know gets the low priority, unless its neighbors are long, because UNKNOWN_CPU_S is
# not above LONG_S.
COMPILE_NICE = 10
LONG_S = 60.0
# The part of the places of a host that its other work never takes (the other work).
LEAST_PART = 1 / 16
# The most small compiles of one build that wait and lend their slots (the wait).
MOST_LENT = 60
# The seconds of the steps after each build, and those of a build that the table does not name (the order).  The numbers
# come from a full round of the gate on two hosts on 2026-12-26.  FIXTURES stands for the fixtures of each build.
FIXTURES = "fixtures"
TAIL_S = {
    "build": 150.0,
    FIXTURES: 75.0,
    "build-tsan": 110.0,
    "build-ubsan-strict": 110.0,
    "build-vessel": 130.0,
    "build-release-v3": 115.0,
    "build-bench-fuzz": 50.0,
    "build-syntax-x86-64": 20.0,
    "build-syntax-aarch64": 20.0,
}
OTHER_TAIL_S = 110.0
# The seconds of a compile for each second of its CPU time, on a host whose CPUs are all busy (the order).
WALL_PER_CPU = 1.2


def write_marshalled(path: str, value: Any) -> None:
    """Write a value of the types of marshal to a file in one step, so a reader never sees a part of it."""
    staging = f"{path}.{os.getpid()}"
    with open(staging, "wb") as handle:
        marshal.dump(value, handle)
    os.replace(staging, path)


def folder_of(name: str) -> str:
    """Return the folder of the target of a compile, such as BUILD/bench for BUILD/bench/CMakeFiles/a.dir/a.cpp.o."""
    return name.partition(TARGETS_FOLDER)[0]


def usual_costs(known: Mapping[str, tuple[int, float]]) -> dict[str, tuple[int, float]]:
    """Return the cost that a new compile of each folder counts with (the costs).

    Complexity: O(n log n) for n known compiles.
    """
    folders: dict[str, list[tuple[int, float]]] = {}
    for name, cost in known.items():
        folders.setdefault(folder_of(name), []).append(cost)
    usual = {}
    for folder, costs in folders.items():
        place = min(len(costs) - 1, int(USUAL_PART * len(costs)))
        peak_mb, cpu_s = (sorted(column)[place] for column in zip(*costs, strict=True))
        usual[folder] = (max(UNKNOWN_PEAK_MB, int(peak_mb)), max(UNKNOWN_CPU_S, cpu_s))
    return usual


class Costs:
    """The peak memory in MB and the CPU time in seconds of each compile, by the name of the compile (the costs).

    `usual` holds the cost of a new compile of each folder, from the compiles of the last sessions.
    """

    def __init__(self, known: Mapping[str, tuple[int, float]] | None = None) -> None:
        """Hold the costs of the last sessions, or none."""
        self.known = dict(known or {})
        self.usual = usual_costs(self.known)

    def of(self, name: str) -> tuple[int, float]:
        """Return the peak and the CPU time that a compile counts with."""
        return self.known.get(name) or self.usual.get(folder_of(name), (UNKNOWN_PEAK_MB, UNKNOWN_CPU_S))

    def nice_of(self, name: str) -> int:
        """Return the nice value of a compile: 0 for one with more than LONG_S of CPU time, else COMPILE_NICE."""
        return 0 if self.of(name)[1] > LONG_S else COMPILE_NICE

    def note(self, name: str, peak_kb: int, cpu_s: float) -> None:
        """Hold the cost of a compile that ended."""
        self.known[name] = (peak_kb >> 10, cpu_s)


def paced(read: Callable[[], float], now: Callable[[], float] = time.monotonic) -> Callable[[], float]:
    """Return a reader that calls `read` at most one time in READ_S seconds, and gives its last value between."""
    last = [-READ_S, 0.0]

    def value() -> float:
        """Read again when the last value is too old."""
        if now() - last[0] >= READ_S:
            last[:] = [now(), read()]
        return last[1]

    return value


class Seats:
    """The places of one host for compiles: their count and their memory (the memory)."""

    __slots__ = ("budget_mb", "count", "held_mb", "other_tasks", "read_mb", "running", "shared_mb", "spare_mb")

    def __init__(
        self, cpus: int, budget_mb: int, spare_mb: float = 0.0, read_mb: Callable[[], float] | None = None
    ) -> None:
        """Hold the places of a host with a count of CPUs and the most that the sum of the peaks can be.

        `read_mb` gives the free memory of the host.  Below `spare_mb` of it, a host with a compile takes no other one.
        With no reader, only the count and the peaks give the limit.
        """
        self.count = int(cpus * PLACES_PER_CPU)
        self.budget_mb = budget_mb
        self.spare_mb = spare_mb
        self.read_mb: Callable[[], float] = read_mb or (lambda: self.spare_mb)
        # The tasks of the host that can run and are no compile of the desk (the other work).
        self.other_tasks: Callable[[], float] = lambda: 0.0
        # The sum of the peaks that the memory of the other work leaves for the compiles (the memory).
        self.shared_mb: Callable[[], float] = lambda: math.inf
        self.running = 0
        # The sum of the peaks of the small compiles and that of the large ones.
        self.held_mb = [0, 0]

    def follow(self, free_mb: int, own_mb: int) -> None:
        """Take the budget and the spare part from the free memory and the memory that the session holds (the memory)."""
        usable_mb = free_mb + own_mb
        self.budget_mb = int(usable_mb * PEAK_PART)
        self.spare_mb = usable_mb * SPARE_PART

    def has_place(self) -> bool:
        """Tell if the host has a place beside its other work, whatever the memory (the other work)."""
        least = min(self.count, max(1, int(self.count * LEAST_PART)))
        return self.running < max(least, self.count - self.other_tasks())

    def fits(self, need_mb: int, is_alone: bool) -> bool:
        """Tell if the host has a place for a compile with a peak.  A host with no large compile takes one of each size.

        With `is_alone` true, the size of the compile can use the whole budget (the memory).
        """
        held_mb, other_mb = self.held_mb[need_mb > LARGE_MB], self.held_mb[need_mb <= LARGE_MB]
        budget_mb = min(self.budget_mb, self.shared_mb())
        most_mb = budget_mb - other_mb
        if not is_alone:
            most_mb = min(most_mb, budget_mb // 2)
        if not self.has_place() or (held_mb and held_mb + need_mb > most_mb):
            return False
        return not self.running or self.read_mb() >= self.spare_mb

    def change(self, count: int, need_mb: int) -> None:
        """Take a place for a compile with the count 1, or give it back with the count -1."""
        self.running += count
        self.held_mb[need_mb > LARGE_MB] += count * need_mb


class Asking:
    """One compile that asks for a place: its build, its peak, its rank, the hosts that it can take, and its answer."""

    __slots__ = ("answer", "build", "can_go", "need_mb", "order", "rank_s")

    def __init__(self, build: str, need_mb: int, rank_s: float, can_go: bool, number: int) -> None:
        """Hold a compile with no answer.  With `can_go` false, only the near host can take it.

        `number` counts the compiles that asked, so the first of two compiles with one rank goes first.
        """
        self.build = build
        self.need_mb = need_mb
        self.rank_s = rank_s
        self.can_go = can_go
        self.order = (rank_s, -number)
        self.answer: asyncio.Future[Seats] = asyncio.get_running_loop().create_future()

    @property
    def is_large(self) -> bool:
        """Tell if the compile is a large one (the memory)."""
        return self.need_mb > LARGE_MB


class Desk:
    """The places of the two hosts, and the compiles that wait for one, the longest way first (the order)."""

    def __init__(self, near: Seats, costs: Costs, now: Callable[[], float] = time.monotonic) -> None:
        """Hold the places of the near host, the known costs and the clock.  open_far() gives the places of a far host."""
        self.costs = costs
        self.near = near
        self.far = Seats(0, 0)
        # The compiles that wait, by their size and by whether the far host can take them (the queues).  The last one
        # of a queue has the longest way.
        self.queues: dict[tuple[bool, bool], list[Asking]] = {
            (is_large, can_go): [] for is_large in (False, True) for can_go in (False, True)
        }
        # The count of the small compiles of each build that wait, and that of all compiles that asked.
        self.waiting_small: Counter[str] = Counter()
        self.asked = 0
        self.now = now
        # The time of the last ask of a small compile and that of a large one, empty before the first ask.
        self.asked_s: list[float] = []
        # The tests that run on the near host (the tests).
        self.tests_here = 0

    def is_far_asked(self) -> bool:
        """Tell if a compile that can go to the far host waits for a place."""
        return any(self.queues[is_large, True] for is_large in (False, True))

    def takes_test(self, name: str) -> bool:
        """Tell if the far host takes a test now: it has less work than the near one, and no compile waits for it.

        Complexity: constant.
        """
        far, near = self.far, self.near
        if not far.count or self.is_far_asked():
            return False
        # The tests of the near host are also a part of its other work, but the desk reads that count only each READ_S.
        here = near.running + max(near.other_tasks(), self.tests_here)
        return far.running * near.count <= here * far.count and far.fits(self.costs.of(name)[0], True)

    @contextlib.contextmanager
    def tested(self, name: str, is_far: bool) -> Iterator[None]:
        """Count a test on its host for the block.  A test of the far host holds a place and its memory there."""
        need_mb = self.costs.of(name)[0]
        if is_far:
            self.far.change(1, need_mb)
        else:
            self.tests_here += 1
        try:
            yield
        finally:
            if is_far:
                self.far.change(-1, need_mb)
                self.settle()
            else:
                self.tests_here -= 1

    def open_far(self, cpus: int, free_mb: int, read_mb: Callable[[], float]) -> None:
        """Give out the places of a far host with a count of CPUs, its free memory, and the last value of that memory."""
        self.far = Seats(cpus, 0, 0.0, read_mb)
        self.far.follow(free_mb, 0)

    def close_far(self) -> None:
        """Give out no more place of the far host.  Each compile there gives its own place back at its end."""
        self.far.count = 0

    def lone_sizes(self) -> tuple[bool, bool]:
        """Tell if the small compiles can use the whole budget, and if the large ones can (the memory)."""
        if not self.asked_s:
            return False, False
        since_s = self.now() - QUIET_S
        waits = [bool(self.queues[size, False] or self.queues[size, True]) for size in (False, True)]
        is_quiet = [self.asked_s[size] < since_s and not waits[size] for size in (False, True)]
        return is_quiet[True], is_quiet[False]

    def join(self, asking: Asking) -> None:
        """Put a compile into its queue.  Complexity: one binary search."""
        bisect.insort(self.queues[asking.is_large, asking.can_go], asking, key=lambda each: each.order)
        self.waiting_small[asking.build] += not asking.is_large

    def leave(self, asking: Asking) -> None:
        """Take a compile out of its queue, if it is there.  Complexity: one binary search."""
        queue = self.queues[asking.is_large, asking.can_go]
        at = bisect.bisect_left(queue, asking.order, key=lambda each: each.order)
        if at < len(queue) and queue[at] is asking:
            del queue[at]
            self.waiting_small[asking.build] -= not asking.is_large

    def next_for(self, seats: Seats, is_alone: tuple[bool, bool]) -> Asking | None:
        """Return the first compile of a queue that fits a host, the one with the longest way of them, or None (the
        queues)."""
        if not seats.has_place():
            return None
        found: Asking | None = None
        for is_large in (False, True):
            queues = [self.queues[is_large, True]]
            if seats is not self.far:
                queues.append(self.queues[is_large, False])
            # Only the first compile of a size can start, so no other one takes the memory that this one waits for.
            asking = max((queue[-1] for queue in queues if queue), key=lambda each: each.order, default=None)
            if (
                asking is not None
                and (found is None or asking.order > found.order)
                and seats.fits(asking.need_mb, is_alone[is_large])
            ):
                found = asking
        return found

    def settle(self) -> None:
        """Give each free place to the first compile that fits, the places of the far host first (the queues).

        Complexity: one compile of each queue for each place that the function gives, and one more time.
        """
        is_alone = self.lone_sizes()
        for seats in (self.far, self.near):
            while (asking := self.next_for(seats, is_alone)) is not None:
                self.leave(asking)
                # The answer of a compile whose caller ended is cancelled, and the compile needs no place.
                if not asking.answer.done():
                    seats.change(1, asking.need_mb)
                    asking.answer.set_result(seats)

    @contextlib.asynccontextmanager
    async def seated(self, name: str, build: str, can_go: bool, lend: Callable[[], None]) -> AsyncIterator[bool]:
        """Hold a place for a compile of a build for the block, and tell if it is on the far host.

        The function calls `lend` when the compile must wait and can lend its slot (the wait).
        """
        need_mb, cpu_s = self.costs.of(name)
        self.asked += 1
        way_s = cpu_s * WALL_PER_CPU + TAIL_S.get(build, OTHER_TAIL_S)
        asking = Asking(build, need_mb, way_s, can_go, self.asked)
        self.join(asking)
        self.asked_s = self.asked_s or [self.now()] * 2
        self.asked_s[asking.is_large] = self.now()
        try:
            self.settle()
            if not asking.answer.done() and (asking.is_large or self.waiting_small[build] <= MOST_LENT):
                lend()
            seats = await asking.answer
        except BaseException:
            # The caller ended or a read of the host failed, while the compile waited or just after it got its place.
            if asking.answer.done() and not asking.answer.cancelled():
                asking.answer.result().change(-1, need_mb)
                self.settle()
            else:
                asking.answer.cancel()
                self.leave(asking)
            raise
        try:
            yield seats is self.far
        finally:
            seats.change(-1, need_mb)
            self.settle()

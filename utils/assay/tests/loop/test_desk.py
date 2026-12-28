"""The test of the desk, which gives the places of one or two hosts to the compiles of a gate (assay.loop.desk).

`guard selftest tests.loop.test_desk` runs the test.  Each case writes one line.  Exit 0 when each case holds, else 1.
"""

import asyncio
import contextlib

from assay.core import testing
from assay.loop import desk


def cost_cases(expect: testing.Expect) -> None:
    """Hold the cost of a compile that the desk does not know, the costs of the last session, and those of this one."""
    costs = desk.Costs()
    expect("a new compile has the preset cost", costs.of("a.o") == (desk.UNKNOWN_PEAK_MB, desk.UNKNOWN_CPU_S))
    costs.note("a.o", 300 << 10, desk.LONG_S + 1)
    costs.note("b.o", 300 << 10, desk.LONG_S - 1)
    found = [costs.nice_of(name) for name in ("a.o", "b.o", "new.o")]
    expect("only a compile that is known as long keeps the usual priority", found == [0, *[desk.COMPILE_NICE] * 2])
    last = {"a.o": (300, 7.5), "b.o": (200, 2.0)}
    kept = desk.Costs(last)
    expect("the desk knows the costs of the last session", (kept.of("a.o"), kept.of("b.o")) == ((300, 7.5), (200, 2.0)))
    kept.note("a.o", 400 << 10, 8.0)
    expect("the cost of this session replaces the last one", kept.of("a.o") == (400, 8.0))
    expect("the costs of the last session do not change", last["a.o"] == (300, 7.5))


def neighbor_cases(expect: testing.Expect) -> None:
    """Hold the cost of a new compile in a folder of long compiles, in a folder of short ones, and in a new folder."""
    preset = (desk.UNKNOWN_PEAK_MB, desk.UNKNOWN_CPU_S)
    costs = desk.Costs()
    for number in range(10):
        costs.note(f"build/bench/CMakeFiles/b{number}.dir/b.cpp.o", (1000 + 100 * number) << 10, 50.0 + 10 * number)
        costs.note(f"build/test/CMakeFiles/t{number}.dir/t.cpp.o", 200 << 10, 3.0)
    new = "build/bench/CMakeFiles/new.dir/new.cpp.o"
    expect("the costs of one session do not change the cost of its new compiles", costs.of(new) == preset)
    kept = desk.Costs(costs.known)
    found = kept.of(new)
    expect(f"a new compile counts with the cost of its long neighbors: {found}", found == (1900, 140.0))
    expect("a new compile beside long ones keeps the usual priority", kept.nice_of(new) == 0)
    found = kept.of("build/test/CMakeFiles/new.dir/new.cpp.o")
    expect(f"short neighbors do not lower the preset cost: {found}", found == preset)
    expect("a new folder has the preset cost", kept.of("build/tools/CMakeFiles/a.dir/a.cpp.o") == preset)
    kept.note(new, 700 << 10, 20.0)
    expect("a known compile counts with its own cost", kept.of(new) == (700, 20.0))


def seat_cases(expect: testing.Expect) -> None:
    """Hold the places of a host: the count of the compiles, and one half of the memory for each size."""
    seats = desk.Seats(10, 4000)
    expect(f"a host takes {seats.count} compiles", seats.count == 12)
    small, large = 500, desk.LARGE_MB + 200
    seats.change(1, large)
    expect("a second large compile fits in the half of the large ones", seats.fits(large, False))
    seats.change(1, large)
    expect("a third large compile does not fit", not seats.fits(large, False))
    expect("a small compile fits beside the large ones", seats.fits(small, False))
    for _ in range(2):
        seats.change(1, small)
    expect("large compiles alone can use the whole budget", seats.fits(large, True) and not seats.fits(large + 1, True))
    for _ in range(2):
        seats.change(1, small)
    expect("a small compile past the half of the small ones does not fit", not seats.fits(small, False))
    expect("no compile fits past the whole budget", not seats.fits(small, True) and not seats.fits(large, True))
    seats.change(-1, large)
    is_large_only = seats.fits(large, False) and not seats.fits(small, False)
    expect("the end of a large compile gives a place to a large one only", is_large_only)
    expect("a host with no large compile takes one of each size", desk.Seats(1, 0).fits(9000, False))
    expect("a host with no place takes none", not desk.Seats(0, 9000).fits(1, False))
    others = [0.0]
    busy = desk.Seats(80, 900_000)
    busy.other_tasks = lambda: others[0]
    for _ in range(40):
        busy.change(1, small)
    others[0] = busy.count - 41
    expect("a host takes a compile for a CPU that its other work leaves free", busy.fits(small, False))
    others[0] = busy.count - 40
    expect("each other task takes one place", not busy.fits(small, False))
    for _ in range(35):
        busy.change(-1, small)
    others[0] = 900.0
    least = int(busy.count * desk.LEAST_PART)
    expect(f"the other work leaves {least} places", busy.running < least and busy.fits(small, False))
    busy.change(1, small)
    expect("it takes each place above them", busy.running == least and not busy.fits(small, False))
    free = [900.0]
    tight = desk.Seats(10, 90_000, 1000, lambda: free[0])
    expect("a host with little free memory takes its first compile", tight.fits(small, False))
    tight.change(1, small)
    expect("it takes no second one", not tight.fits(small, False))
    free[0] = 1000.0
    expect("it takes the next one when enough memory is free", tight.fits(small, False))
    left = [4000.0]
    shared = desk.Seats(10, 9000)
    shared.shared_mb = lambda: left[0]
    shared.change(1, large)
    is_open = shared.fits(large, False)
    left[0] = 2 * large - 1.0
    expect("the memory that the tests reserve makes the budget smaller", is_open and not shared.fits(large, True))
    left[0] = -5000.0
    expect("with none left, the host takes no second compile of a size", not shared.fits(large, True))
    expect("it takes one compile of each size, so the round goes on", shared.fits(small, False))
    clock, reads = [0.0], [5.0, 6.0]
    value = desk.paced(lambda: reads.pop(0), lambda: clock[0])
    seen = [value(), value()]
    clock[0] = desk.READ_S
    expect("a paced reader keeps its value for a short time", [*seen, value()] == [5.0, 5.0, 6.0])


def follow_cases(expect: testing.Expect) -> None:
    """Hold the budget of the far host while other work there takes memory and gives it back."""
    total_mb, small = 100_000, 500
    free = [20_000.0]
    counter = desk.Desk(desk.Seats(1, 0), desk.Costs())
    counter.open_far(200, int(free[0]), lambda: free[0])
    far = counter.far
    beside = far.budget_mb
    for _ in range(beside // small):
        far.change(1, small)
    expect("beside other work, the far host takes the compiles that its free memory holds", not far.fits(small, True))
    # The other work ends.  The compiles of the session hold 10 GB by now.
    free[0] = total_mb - 10_000
    far.follow(int(free[0]), 10_000)
    expect("the budget grows when the other work gives its memory back", far.fits(small, True))
    empty = desk.Desk(desk.Seats(1, 0), desk.Costs())
    empty.open_far(200, total_mb, lambda: float(total_mb))
    most = (empty.far.budget_mb, empty.far.spare_mb)
    expect("it grows to the budget of a start on a free host", (far.budget_mb, far.spare_mb) == most)
    far.follow(total_mb - 60_000, 60_000)
    expect("the memory of the session itself changes no budget", (far.budget_mb, far.spare_mb) == most)
    # The next work takes 70 GB, and the session holds 10 GB.
    free[0] = 20_000.0
    far.follow(int(free[0]), 10_000)
    expect("the budget falls when other work takes memory", far.budget_mb < most[0] // 3)
    far.change(1, desk.LARGE_MB + small)
    for _ in range(far.budget_mb // small):
        far.change(1, small)
    expect("the far host then takes no compile past that budget", not far.fits(small, True))


def quiet_cases(expect: testing.Expect) -> None:
    """Hold the times at which one size can use the whole budget: not at the start, and after a pause of the other size."""
    taken: list[str] = []
    clock = [100.0]

    async def seat(counter: desk.Desk, name: str, ended: asyncio.Event) -> None:
        """Hold a place until the event, and write the name of the compile."""
        async with counter.seated(name, "build-tsan", True, lambda: None):
            taken.append(name)
            await ended.wait()

    async def ask(counter: desk.Desk, name: str, tasks: list[asyncio.Task[None]], ended: asyncio.Event) -> None:
        """Ask for a place, and let each task run until it waits."""
        tasks.append(asyncio.create_task(seat(counter, name, ended)))
        for _ in range(10):
            await asyncio.sleep(0)

    async def run() -> None:
        """Ask for large compiles past their half, then let the time pass with a small compile that ends."""
        costs = desk.Costs()
        for name, peak_mb in (("large 1", 1000), ("large 2", 1000), ("large 3", 1000), ("small", 500)):
            costs.note(name, peak_mb << 10, 1.0)
        counter = desk.Desk(desk.Seats(10, 3000), costs, lambda: clock[0])
        tasks: list[asyncio.Task[None]] = []
        small_ended, ended = asyncio.Event(), asyncio.Event()
        await ask(counter, "large 1", tasks, ended)
        await ask(counter, "large 2", tasks, ended)
        expect(f"the large compiles keep to their half at the start: {taken}", taken == ["large 1"])
        clock[0] += desk.QUIET_S - 1
        await ask(counter, "small", tasks, small_ended)
        clock[0] += desk.QUIET_S - 1
        await ask(counter, "large 3", tasks, ended)
        expect(f"a small compile asked a short time ago: {taken}", taken == ["large 1", "small"])
        clock[0] += 2
        small_ended.set()
        for _ in range(10):
            await asyncio.sleep(0)
        expect(f"the large compiles use the whole budget: {taken}", taken[2:] == ["large 2", "large 3"])
        ended.set()
        await asyncio.gather(*tasks)

    asyncio.run(run())


def order_cases(expect: testing.Expect) -> None:
    """Hold the order: the far host first, the longest compile that fits first, and the end of the far host."""
    taken: list[str] = []
    lent: list[str] = []

    async def seat(counter: desk.Desk, name: str, build: str, ended: asyncio.Event) -> None:
        """Hold a place until the event, and write the name of the compile with its host."""
        async with counter.seated(name, build, True, lambda: lent.append(name)) as is_far:
            taken.append(f"{name} {'far' if is_far else 'here'}")
            await ended.wait()

    async def settled() -> None:
        """Let each task run until it waits."""
        for _ in range(10):
            await asyncio.sleep(0)

    async def run() -> None:
        """Ask for places with room for one compile on each host, then end the compiles one at a time."""
        costs = desk.Costs()
        seconds = {"one": 5.0, "two": 5.0, "short": 1.0, "long": 90.0, "later": 0.5}
        for name, cpu_s in seconds.items():
            costs.note(name, 100 << 10, cpu_s)
        counter = desk.Desk(desk.Seats(1, 2000), costs)
        counter.open_far(1, 2000, lambda: 2000.0)
        ends = {name: asyncio.Event() for name in seconds}
        tasks = []
        for name, end in ends.items():
            tasks.append(asyncio.create_task(seat(counter, name, "build-tsan", end)))
            await settled()
        expect(f"the far host gets the first compile and this host the next: {taken}", taken == ["one far", "two here"])
        expect(f"each compile that waits lends its slot: {lent}", lent == ["short", "long", "later"])
        ends["two"].set()
        await settled()
        expect(f"the longest compile gets the free place: {taken}", taken[2:] == ["long here"])
        counter.close_far()
        ends["one"].set()
        await settled()
        expect("a host that ended gives out no place", len(taken) == 3)
        for end in ends.values():
            end.set()
        await asyncio.gather(*tasks)
        expect(f"the others run here in their order: {taken}", taken[3:] == ["short here", "later here"])
        expect("each end gives its place back", (counter.far.running, counter.near.running) == (0, 0))
        async with counter.seated("one", "build", False, lambda: None) as is_far:
            expect("a compile that must stay here gets a place here", not is_far)

    asyncio.run(run())


def build_cases(expect: testing.Expect) -> None:
    """Hold the rules for one build: the build that goes first, and the most compiles that lend their slots."""
    taken: list[str] = []
    lent: list[str] = []

    async def seat(counter: desk.Desk, name: str, build: str) -> None:
        """Take a place, write the name of the compile, and give the place back."""
        async with counter.seated(name, build, True, lambda: lent.append(build)):
            taken.append(name)

    async def run() -> None:
        """Fill the one place of a host, let many compiles of two builds wait, and give the place back."""
        counter = desk.Desk(desk.Seats(1, 2000), desk.Costs())
        others = [f"other {at}" for at in range(desk.MOST_LENT + 5)]
        for name, cpu_s in (("long", 30.0), ("first", 1.0), *((name, 0.1) for name in others)):
            counter.costs.note(name, 100 << 10, cpu_s)
        async with counter.seated("holder", "build-tsan", True, lambda: None):
            named = [("long", "build-tsan"), ("first", "build"), *((name, "build-tsan") for name in others)]
            # The desk does not know these compiles, so they count as large ones.
            named += [(f"large {at}", "build-vessel") for at in range(desk.MOST_LENT + 5)]
            tasks = [asyncio.create_task(seat(counter, name, build)) for name, build in named]
            for _ in range(10):
                await asyncio.sleep(0)
            counts = [lent.count(build) for build in ("build-tsan", "build", "build-vessel")]
            most = desk.MOST_LENT
            expect(f"each build lends slots of its own: {counts}", counts[:2] == [most, 1])
            expect(f"each large compile that waits lends its slot: {counts}", counts[2] == most + 5)
        await asyncio.gather(*tasks)
        places = [taken.index(name) for name in ("first", "long", others[0])]
        expect(
            f"a short compile goes before a longer one when more steps follow its build: {places}",
            places == sorted(places),
        )

    asyncio.run(run())


def pass_cases(expect: testing.Expect) -> None:
    """Hold the first compile of a size that needs more memory than one end gives back: no other one passes it."""
    taken: list[str] = []

    async def seat(counter: desk.Desk, name: str, can_go: bool, ended: asyncio.Event) -> None:
        """Hold a place until the event, and write the name of the compile."""
        async with counter.seated(name, "build-tsan", can_go, lambda: None):
            taken.append(name)
            await ended.wait()

    async def settled() -> None:
        """Let each task run until it waits."""
        for _ in range(10):
            await asyncio.sleep(0)

    async def run(can_wide_go: bool) -> None:
        """Fill the half of the large compiles, let a wide and a narrow one wait, and end the others one at a time."""
        taken.clear()
        costs = desk.Costs()
        sizes = {"first": 1000, "second": 1000, "wide": 1900, "narrow": 900}
        for name, peak_mb in sizes.items():
            costs.note(name, peak_mb << 10, 90.0 if name == "wide" else 1.0)
        counter = desk.Desk(desk.Seats(10, 4000), costs, lambda: 0.0)
        ends = {name: asyncio.Event() for name in sizes}
        tasks = []
        for name, end in ends.items():
            tasks.append(asyncio.create_task(seat(counter, name, name != "wide" or can_wide_go, end)))
            await settled()
        ends["first"].set()
        await settled()
        expect(f"the memory of one end stays free for the longest compile: {taken}", taken == ["first", "second"])
        ends["second"].set()
        await settled()
        expect(f"the longest compile goes first when it fits: {taken}", taken[2:] == ["wide"])
        ends["wide"].set()
        ends["narrow"].set()
        await asyncio.gather(*tasks)
        expect(f"the next one follows it: {taken}", taken[3:] == ["narrow"])

    asyncio.run(run(True))
    # The same holds when only the near host can take the longest compile.
    asyncio.run(run(False))


def fault_cases(expect: testing.Expect) -> None:
    """Hold a read of the host that fails: the caller gets the error, and the desk keeps no compile and no place."""

    def fail() -> float:
        """Fail as a read of a file does."""
        raise OSError("a planted error")

    async def run() -> None:
        """Ask for a place while the read fails, and then again."""
        counter = desk.Desk(desk.Seats(1, 9000), desk.Costs())
        counter.near.other_tasks = fail
        with contextlib.suppress(OSError):
            async with counter.seated("a.o", "build", True, lambda: None):
                expect("a caller whose read fails gets no place", False)
        left = sum(len(queue) for queue in counter.queues.values()), counter.near.running
        counter.near.other_tasks = lambda: 0.0
        async with counter.seated("b.o", "build", True, lambda: None):
            expect(f"no compile and no place stays behind: {left}", (left, counter.near.running) == ((0, 0), 1))

    asyncio.run(run())


class CountedSeats(desk.Seats):
    """The places of a host that count the questions of the desk."""

    __slots__ = ("asked",)

    def __init__(self, cpus: int, budget_mb: int) -> None:
        """Hold the places with no question."""
        super().__init__(cpus, budget_mb)
        self.asked = 0

    def fits(self, need_mb: int, is_alone: bool) -> bool:
        """Count the question, and answer it as each host does."""
        self.asked += 1
        return super().fits(need_mb, is_alone)


def queue_cases(expect: testing.Expect) -> None:
    """Hold the queues: the cost of an end with many compiles that wait, and a caller that ends while it waits."""
    unused = desk.Desk(desk.Seats(4, 9000), desk.Costs())
    unused.settle()
    expect("a desk that no compile asked gives out no place", unused.near.running == 0)
    taken: list[str] = []

    async def seat(counter: desk.Desk, name: str, ended: asyncio.Event) -> None:
        """Hold a place until the event."""
        async with counter.seated(name, "build-tsan", True, lambda: None):
            taken.append(name)
            await ended.wait()

    async def run() -> None:
        """Let thousands of compiles wait for one place, end some callers, and then end the compile of the place."""
        near = CountedSeats(1, 9000)
        costs = desk.Costs()
        names = [f"unit {at}" for at in range(3000)]
        for at, name in enumerate(names):
            costs.note(name, 100 << 10, float(at))
        counter = desk.Desk(near, costs)
        ended = asyncio.Event()
        tasks = {}
        for name in names:
            tasks[name] = asyncio.create_task(seat(counter, name, ended))
        for _ in range(5):
            await asyncio.sleep(0)
        waiting = sum(len(queue) for queue in counter.queues.values())
        expect(f"one compile runs and the others wait: {waiting}", (taken, waiting) == (["unit 0"], 2999))
        tasks["unit 2999"].cancel()
        tasks["unit 2998"].cancel()
        near.asked = 0
        ended.set()
        await tasks["unit 0"]
        cost = near.asked
        expect(f"the end of one compile asks about a few of them: {cost}", 0 < cost <= 8)
        await asyncio.gather(*tasks.values(), return_exceptions=True)
        expect("a caller that ended while it waited gets no place", not {"unit 2998", "unit 2999"} & set(taken))
        expect("the next one goes first", taken[1] == "unit 2997")
        left = (sum(len(queue) for queue in counter.queues.values()), near.running, counter.waiting_small.total())
        expect(f"no compile and no place is left: {left}", left == (0, 0, 0))
        late = asyncio.create_task(seat(counter, "unit 5", ended))
        holder = counter.seated("unit 6", "build-tsan", True, lambda: None)
        async with holder:
            await asyncio.sleep(0)
            await asyncio.sleep(0)
        late.cancel()
        await asyncio.gather(late, return_exceptions=True)
        expect(f"a caller that ends just after it got its place gives it back: {near.running}", near.running == 0)

    asyncio.run(run())


def main(argv: list[str]) -> int:
    """Run each case, and return 0 when each case holds."""
    cases = (
        cost_cases,
        neighbor_cases,
        seat_cases,
        follow_cases,
        quiet_cases,
        order_cases,
        build_cases,
        pass_cases,
        fault_cases,
        queue_cases,
    )
    return testing.run(__name__.removeprefix("assay."), argv, cases)

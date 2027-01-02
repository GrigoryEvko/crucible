"""The test of the compare of the benches of a build with the ones of main (assay.loop.speed).

`guard selftest tests.loop.test_speed` runs the test.  Each case writes one
line.  Exit 0 when each case holds, else 1.

The compare must refuse a row only when its median is past the limit and its
runs are slower than the ones of main by more than the noise.  A row that it
cannot measure gets a line.  The programs of main must change only to a bench
whose compare passed in the accepted run.
"""

import itertools
import json
import os
import tempfile
from collections.abc import Callable, Iterator, Mapping, Sequence
from contextlib import contextmanager
from dataclasses import replace
from pathlib import Path
from unittest import mock

from assay.core import testing
from assay.core.exit import ExitCode
from assay.loop import bench, bench_line, bench_record, speed

WORDS = 'the owner, 2026-12-29: "this price is fine"'
NOISY = [100.0, 97.0, 103.0, 98.0, 102.0, 99.0, 101.0, 96.0, 104.0]
NONE = speed.Exceptions({})
# The two L3 groups of a planted host.
GROUP_A = tuple(range(224, 240, 2))
GROUP_B = tuple(range(240, 256, 2))
RunOne = Callable[[str, int], bench_record.RunRecord]


def record_of(side: str, order: int, p50: float, p99: float = 200.0, name: str = "push") -> bench_record.RunRecord:
    """Return a planted valid record of a run with one row."""
    report: dict[str, float | str] = {
        "name": name,
        "p50": p50,
        "p99": p99,
        "max": p99 * 2,
        "cv": 0.01,
    }
    return bench_record.RunRecord(
        f"{side}{order}",
        "bench_a",
        "/tree",
        "abc",
        "def",
        "host",
        (224,),
        {"cpu224": 0.0},
        1.0,
        0,
        (report,),
        (),
    )


def ended(side: str, order: int) -> bench_record.RunRecord:
    """Return a planted record of a program that ends with an error."""
    return replace(record_of(side, order, 1.0), exit=134, reports=(), reasons=("exit 134",))


def run_of(times: Mapping[str, Sequence[float]], p99: float = 200.0) -> RunOne:
    """Return a runner that gives the p50 of each side in each order, and the last one after them.

    `p99` is the one of the build, and each other side has 200 ns.
    """

    def run_one(side: str, order: int) -> bench_record.RunRecord:
        """Give the planted record of one side."""
        values = times[side]
        return record_of(
            side,
            order,
            values[min(order, len(values)) - 1],
            p99 if side == speed.BUILD else 200.0,
        )

    return run_one


def judged(run_one: RunOne, mains: Sequence[str] = (speed.MAIN,)) -> tuple[int, list[tuple[str, str]], int]:
    """Return the runs of the build in a compare, the kind and the main of each slower row, and the exit."""
    ran: list[str] = []

    def counted(side: str, order: int) -> bench_record.RunRecord:
        """Count a run and give its record."""
        ran.append(side)
        return run_one(side, order)

    found = speed.compare(counted, lambda row: NONE.limit_of("bench_a", row), mains)
    slower = [(row.kind, row.beside) for row in found.slower_rows()]
    return ran.count(speed.BUILD), slower, speed.shown(speed.Bench("bench_a", 1), found)


def compared(
    build: Sequence[float], main: Sequence[float] = (100.0,), p99: float = 200.0
) -> tuple[int, list[str], int]:
    """Return the groups of a compare with one main, the kinds of its slower rows, and its exit."""
    groups, slower, status = judged(run_of({speed.MAIN: main, speed.BUILD: build}, p99))
    return groups, [kind for kind, _beside in slower], status


def compare_cases(expect: testing.Expect) -> None:
    """Hold the refusal of a slower row, and each reason to pass."""
    step, good, bad = speed.STEP, ExitCode.OK, ExitCode.FINDINGS
    look, most = speed.ORDERS, speed.LOOKS * speed.ORDERS
    expect(
        "equal programs pass after the first groups",
        compared([100.0]) == (step, [], good),
    )
    expect("a p50 that is 4 % slower passes", compared([104.0]) == (step, [], good))
    expect(
        "a p50 that is 6 % slower in each run is refused",
        compared([106.0]) == (most, ["p50"], bad),
    )
    expect(
        "a p99 that is 9 % slower passes",
        compared([100.0], p99=218.0) == (step, [], good),
    )
    expect(
        "a p99 that is 12 % slower in each run is refused",
        compared([100.0], p99=224.0) == (most, ["p99"], bad),
    )
    expect(
        "a row that is 8 % slower is refused, also when each side changes by 4 % from run to run",
        compared([time * 1.08 for time in NOISY], NOISY) == (most, ["p50"], bad),
    )
    expect(
        "a row whose slow and fast runs mix with the ones of main passes",
        compared([112.0, 111.0, 97.0, 113.0, 98.0, 112.0, 96.0, 111.0, 112.0], NOISY) == (look, [], good),
    )
    expect(
        "a row that is slower only in the first groups passes after the next ones",
        compared([120.0] * step + [99.0]) == (look, [], good),
    )
    ran: list[tuple[str, int]] = []

    def by_look(slow_look: int) -> RunOne:
        """Return a runner whose build is 12 % slower in one look, and as fast as main in the other one."""
        ran.clear()

        def run_one(side: str, order: int) -> bench_record.RunRecord:
            """Give the planted record of one side, and keep the run."""
            number = sum(place == side for place, _order in ran)
            ran.append((side, order))
            is_slow = side == speed.BUILD and number // look == slow_look
            return record_of(side, order, 112.0 if is_slow else 100.0)

        return run_one

    found = judged(by_look(0))
    expect(
        f"a row that is slower only in the first look passes after the second one: {found}",
        found == (most, [], good),
    )
    first, second = ran[: 2 * look], ran[2 * look :]
    expect(
        "the second look runs each order of each side one time, and the two sides in the other turn",
        sorted(first) == sorted(second) and [side for side, _ in first] == [side for side, _ in second][::-1],
    )
    found = judged(by_look(1))
    expect(
        f"a row that is as fast as main in the first groups gets no second look: {found}",
        found == (step, [], good),
    )


def step_cases(expect: testing.Expect) -> None:
    """Hold that one step of the clock refuses no row, and that a larger loss still does."""

    def with_step(main_ns: float, build_ns: float, step_ns: float) -> tuple[int, list[str], int]:
        """Return the result of a compare of two constant rows, whose build gives the step of its clock."""

        def run_one(side: str, order: int) -> bench_record.RunRecord:
            """Give the planted record of one side."""
            record = record_of(side, order, build_ns if side == speed.BUILD else main_ns)
            fields = {"step_ns": step_ns} if side == speed.BUILD else {}
            return replace(record, reports=({**record.reports[0], **fields},))

        groups, slower, status = judged(run_one)
        return groups, [kind for kind, _beside in slower], status

    step, most, good, bad = speed.STEP, speed.LOOKS * speed.ORDERS, ExitCode.OK, ExitCode.FINDINGS
    expect(
        "a p50 one step of the clock above main passes, also when the step is 7.5 %",
        with_step(8.151, 8.763, 0.612) == (step, [], good),
    )
    expect(
        "the same two medians on a fine clock are refused",
        with_step(8.151, 8.763, 0.01) == (most, ["p50"], bad),
    )
    expect(
        "a p50 two such steps above main is refused",
        with_step(8.151, 9.375, 0.612) == (most, ["p50"], bad),
    )


def raised(run_one: RunOne) -> str:
    """Return the class and the text of the error of a compare, or ""."""
    try:
        speed.compare(run_one, lambda row: 5.0)
    except (speed.SpeedError, speed.KeptError) as problem:
        return f"{type(problem).__name__}: {problem}"
    return ""


def broken_cases(expect: testing.Expect) -> None:
    """Hold what the compare does with a program that ends with an error, and with runs of two kinds."""
    build = raised(lambda side, order: ended(side, order) if side == speed.BUILD else record_of(side, order, 100.0))
    expect(
        f"a program of the build that ends with an error refuses it: {build}",
        build.startswith("SpeedError: "),
    )
    main = raised(lambda side, order: ended(side, order) if side == speed.MAIN else record_of(side, order, 100.0))
    expect(
        f"a program of main that ends with an error does not: {main}",
        main.startswith("KeptError: "),
    )

    def drained(side: str, order: int) -> bench_record.RunRecord:
        """Give a record of the build with the end read of another harness."""
        record = record_of(side, order, 100.0)
        reports = tuple({**report, "end_read": "drained"} for report in record.reports)
        return replace(record, reports=reports) if side == speed.BUILD else record

    kinds = raised(drained)
    expect(
        f"a change of the harness makes the programs of main unusable: {kinds}",
        kinds.startswith("KeptError: "),
    )


def dropping(side: str, orders: Sequence[int], build: float = 100.0) -> RunOne:
    """Return a runner that drops the row of one side in some orders, with 100 ns on main and `build` ns here."""

    def run_one(place: str, order: int) -> bench_record.RunRecord:
        """Give the planted record of one side."""
        record = record_of(place, order, build if place == speed.BUILD else 100.0)
        return replace(record, drops={"push": "the thread slept"}) if place == side and order in orders else record

    return run_one


def unmeasured_cases(expect: testing.Expect) -> None:
    """Hold each row that has too few clean pairs, and each row that only one side has."""
    skipped, look = ExitCode.SKIPPED, speed.ORDERS
    expect(
        f"the smallest count of pairs that can refuse is 7: {speed.NEEDED}",
        speed.NEEDED == 7,
    )
    found = judged(dropping(speed.MAIN, (3, 5, 7), 1000.0))
    expect(
        f"a row that is ten times slower with six clean pairs is not decided: {found}",
        found == (look, [], skipped),
    )
    found = judged(dropping(speed.MAIN, range(1, 10)))
    expect(
        f"a bench with no clean pair is not measured: {found}",
        found == (speed.STEP, [], skipped),
    )
    found = judged(dropping(speed.BUILD, range(1, 10)))
    refused = (speed.LOOKS * look, [("p50", speed.MAIN)], ExitCode.FINDINGS)
    expect(
        f"a row that only the build cannot measure any more is refused one time: {found}",
        found == refused,
    )
    names = {speed.MAIN: "push", speed.BUILD: "push all"}
    lost = speed.compare(
        lambda side, order: record_of(side, order, 100.0, name=names[side]),
        lambda row: 5.0,
    ).lost
    expect(f"a row that only main has is named: {lost}", lost == {speed.MAIN: ("push",)})


def earlier_cases(expect: testing.Expect) -> None:
    """Hold the compare with the older main: small losses that add up, and the limits of that side."""
    times = {speed.EARLIER: [100.0], speed.MAIN: [108.0], speed.BUILD: [112.0]}
    found = judged(run_of(times), speed.SETS)
    expect(
        f"a loss of 4 % beside main that makes 12 % beside the older main is refused: {found}",
        found == (speed.LOOKS * speed.ORDERS, [("p50", speed.EARLIER)], ExitCode.FINDINGS),
    )
    ran: list[str] = []

    def noted(side: str, order: int) -> bench_record.RunRecord:
        """Keep the order of the runs."""
        ran.append(side)
        return record_of(side, order, 100.0)

    speed.compare(noted, lambda row: 5.0, speed.SETS)
    turned = [
        speed.MAIN,
        speed.BUILD,
        speed.EARLIER,
        speed.EARLIER,
        speed.BUILD,
        speed.MAIN,
    ]
    expect(f"the next group runs in the turned order: {ran[:6]}", ran[:6] == turned)


def chance_cases(expect: testing.Expect) -> None:
    """Hold the rank test and the test of the drops against the count of each case."""
    slow, fast = [4.0, 5.0, 6.0], [1.0, 2.0, 3.0]
    expect(
        "one order of 20 puts each run of the build behind main",
        speed.chance_of(fast, slow) == 1 / 20,
    )
    expect(
        "each order is as good as the best one of main",
        speed.chance_of(slow, fast) == 1.0,
    )
    counts = [0] * 26
    for places in itertools.combinations(range(10), 5):
        rest = [place for place in range(10) if place not in places]
        counts[sum(first > second for first in places for second in rest)] += 1
    expect(
        "the orders agree with each order of 5 and 5",
        counts == [speed.orders_of(k, 5, 5) for k in range(26)],
    )
    drawn = [sum(place >= 4 for place in clean) for clean in itertools.combinations(range(8), 4)]
    share = sum(build <= 1 for build in drawn) / len(drawn)
    expect(
        "the chance of the drops agrees with each draw of 4 clean runs",
        speed.chance_of_drops(3, 1, 4) == share,
    )


def refused(text: str) -> bool:
    """Tell if the reader refuses a text of the exceptions."""
    try:
        speed.read_exceptions(text, ())
    except speed.SpeedError:
        return True
    return False


def exception_cases(expect: testing.Expect) -> None:
    """Hold the limit of an exception beside each main, its one use, and the refusal of each wrong line."""
    line, second = (
        f"bench_a | push | p50 | 30 | {WORDS}",
        f"bench_a | push | p50 | 12 | {WORDS}",
    )
    row = speed.Row("push", "p50", (100.0,), (110.0,))
    older = replace(row, beside=speed.EARLIER)

    def limit(text: str, used: Sequence[str], place: speed.Row, name: str = "bench_a") -> float:
        """Return the limit of a row with a text of the exceptions, rounded to a thousandth of a percent."""
        return round(speed.read_exceptions(text, used).limit_of(name, place), 3)

    expect(
        "an exception raises the limit of its row",
        limit(f"# a comment\n{line}\n", (), row) == 30.0,
    )
    expect(
        "an exception holds for its own bench only",
        limit(line, (), row, "bench_b") == 5.0,
    )
    expect(
        "a line that main had before does not count again",
        limit(line, (line,), row) == 5.0,
    )
    expect(
        "the usual limit beside the older main is two times the one beside main",
        limit("", (), older) == 10.0,
    )
    both = limit(f"{line}\n{second}", (), older)
    expect(
        f"two lines multiply beside the older main, and the usual limit comes on top: {both}",
        both == 60.16,
    )
    wrong = {
        "no words of the owner": "bench_a | push | p50 | 12 | it is fine",
        "an unknown kind": f"bench_a | push | max | 12 | {WORDS}",
        "a percent that is no number": f"bench_a | push | p50 | much | {WORDS}",
        "a percent at the limit": f"bench_a | push | p50 | 5 | {WORDS}",
        "too few fields": f"bench_a | push | {WORDS}",
    }
    for label, text in wrong.items():
        expect(f"the reader refuses a line with {label}", refused(text))


def turn_cases(expect: testing.Expect) -> None:
    """Hold that the benches of one turn fit on the reserved cores."""
    benches = [speed.Bench(str(place), cores) for place, cores in enumerate((1, 1, 6, 9, 1))]
    turns = [[item.cores for item in turn] for turn in speed.turns_of(benches, 16)]
    expect(
        f"a bench of nine cores beside eight others waits for a turn of its own: {turns}",
        turns == [[1, 1, 6, 1], [9]],
    )
    alone = [[item.cores for item in turn] for turn in speed.turns_of(benches, 0)]
    expect(
        "with no reserved cores, each bench has a turn of its own",
        alone == [[1], [1], [6], [9], [1]],
    )
    order = (*GROUP_A, *GROUP_B)
    turn = [speed.Bench(str(place), cores) for place, cores in enumerate((1, 6, 2, 6))]
    parts = list(speed.parts_of_turn(turn, order, (GROUP_A, GROUP_B)).values())
    held = [core for part in parts for core in part.order]
    expect(
        f"the benches of a turn take disjoint cores, each in one L3 group, with an idle core as the setup core: {parts}",
        [len(part.order) for part in parts] == [1, 6, 2, 6]
        and len(set(held)) == len(held)
        and all(set(part.order) <= set(GROUP_A) or set(part.order) <= set(GROUP_B) for part in parts)
        and all(part.setup in order and part.setup not in held for part in parts),
    )
    full = speed.parts_of_turn([speed.Bench("a", 8), speed.Bench("b", 8)], order, (GROUP_A, GROUP_B))
    expect(
        f"with no idle core, the last slot of each bench is its setup core: {list(full.values())}",
        all(part.setup == part.order[-1] for part in full.values()),
    )
    expect(
        "a bench that needs more cores than the claim has gets no part",
        speed.parts_of_turn([speed.Bench("a", 17)], order, (GROUP_A, GROUP_B)) == {},
    )
    for part in (speed.Part((224, 226), 238), speed.Part((240,))):
        expect(
            f"a part reads back from its word {part.text()}",
            speed.Part.of_text(part.text()) == part,
        )


def refuse_claim(count: int | None, limit_s: float) -> speed.ClaimOfHost:
    """Refuse each claim of a compare, as on a host whose cores other benches hold."""
    raise speed.CoresHeld(f"other benches held the reserved cores for {limit_s:.0f} s, and the claim takes {count}")


# A host whose cores other benches hold.
HELD_HOST = speed.Host(refuse_claim, lambda: len(GROUP_A))


def claim_cases(expect: testing.Expect) -> None:
    """Hold on which claims the benches run while another claim holds an L3 group."""
    small, group, large = speed.Bench("small", 1), speed.Bench("group", 8), speed.Bench("large", 9)

    def ran(
        is_whole_free: Callable[[float], bool], is_group_free: bool, group_wait_s: float = 0.0
    ) -> tuple[list[object], list[str]]:
        """Run the three benches on a planted host, and return the claims that it saw and the benches that ran.

        The claim of one group gets its cores after `group_wait_s` seconds of the planted clock.
        """
        claims: list[object] = []
        now = 0.0

        @contextmanager
        def claim(count: int | None, limit_s: float) -> Iterator[bench.Placement]:
            """Give the whole host, one group, or no core."""
            nonlocal now
            claims.append((count, limit_s))
            now += 0.0 if count is None else group_wait_s
            if not (is_whole_free(limit_s) if count is None else is_group_free):
                raise speed.CoresHeld("another claim holds a core")
            order = (*GROUP_A, *GROUP_B) if count is None else GROUP_A
            yield bench.Placement(order, bench.Reserved(order, "partition", "bench.slice"), (), order=order)

        def run_turn(build: Path, kept: Path, parts: Mapping[speed.Bench, speed.Part]) -> dict[speed.Bench, object]:
            """Pass each bench of a turn with no run."""
            return {item: (ExitCode.OK, "") for item in parts}

        host = speed.Host(claim, lambda: len(GROUP_A), lambda: now)
        with mock.patch.object(speed, "run_turn", run_turn):
            results = speed.run_benches(Path("build"), Path("kept"), (small, group, large), host)
        return claims, [item.name for item, (status, _) in results.items() if status == ExitCode.OK]

    whole, one_group, whole_later = (None, 0.0), (8, speed.WAIT_LIMIT_S), (None, speed.WAIT_LIMIT_S)
    claims, passed = ran(lambda limit_s: True, True)
    expect(
        f"on a free host, one claim takes each core for all the benches: {claims} {passed}",
        claims == [whole] and sorted(passed) == ["group", "large", "small"],
    )
    claims, passed = ran(lambda limit_s: False, True)
    expect(
        f"beside a long claim in one group, the benches that fit run in the other, and the larger one does not: "
        f"{claims} {passed}",
        claims == [whole, one_group, whole_later] and sorted(passed) == ["group", "small"],
    )
    claims, passed = ran(lambda limit_s: limit_s > 0, True)
    expect(
        f"a larger bench runs when the other claim ends within the wait: {passed}",
        sorted(passed) == ["group", "large", "small"],
    )
    claims, _ = ran(lambda limit_s: False, True, 200.0)
    expect(
        f"the two claims of a compare share one wait: {claims}",
        claims == [whole, one_group, (None, speed.WAIT_LIMIT_S - 200.0)],
    )
    claims, passed = ran(lambda limit_s: False, False)
    expect(
        f"with no free group, no bench is measured, after one wait: {claims} {passed}",
        claims == [whole, one_group] and not passed,
    )


def booking_cases(expect: testing.Expect) -> None:
    """Hold which changes book the reserved cores of the host for a landing."""
    with tempfile.TemporaryDirectory(prefix="speed-test-") as scratch:
        locks = Path(scratch)

        def booking(changed: Sequence[str], room: int) -> str | None:
            """Return the text of the booking of a change on a host with `room` cores in its largest L3 group."""
            with (
                mock.patch.object(speed, "room_of_host", lambda: room),
                mock.patch.object(bench, "core_lock_dir", lambda: locks),
                speed.booked_cores(changed, "the landing of 1a2b3c4d5e"),
            ):
                return bench_line.booking_of(locks)

        expect(
            "a change of a header books the cores",
            booking(["test/test_a.cpp", "include/fixy/Core.h"], 8) == "the landing of 1a2b3c4d5e",
        )
        expect(
            "a change of tests and of tools books no core", booking(["test/test_a.cpp", "utils/bin/loop"], 8) is None
        )
        expect("a host that reserves no core has no booking", booking(["src/A.cpp"], 0) is None)
        expect("the booking ends with its block", not any((locks / bench_line.LINE_DIR).iterdir()))


@contextmanager
def planted() -> Iterator[tuple[Path, Path]]:
    """Give a build with the programs of one bench and a tree with the exceptions, with a cache root of their own."""
    before = os.environ.get("CRUCIBLE_CACHE_DIR")
    with tempfile.TemporaryDirectory(prefix="speed-test-") as scratch:
        root = Path(scratch)
        os.environ["CRUCIBLE_CACHE_DIR"] = str(root / "cache")
        (root / "utils").mkdir()
        (root / speed.EXCEPTIONS).write_text("# no line\n", encoding="utf-8")
        directory = root / "build" / speed.DIRECTORY
        directory.mkdir(parents=True)
        (directory / speed.PROGRAMS).write_text("bench_a 1\n", encoding="utf-8")
        write_programs(directory, "first")
        (root / "cache" / speed.STORE).mkdir(parents=True)
        try:
            yield root / "build", root
        finally:
            if before is None:
                del os.environ["CRUCIBLE_CACHE_DIR"]
            else:
                os.environ["CRUCIBLE_CACHE_DIR"] = before


def write_programs(directory: Path, text: str) -> None:
    """Write a script in place of each program of the bench."""
    for order in range(1, speed.ORDERS + 1):
        (directory / f"bench_a.{order}").write_text(f"#!/bin/sh\necho {text}\n", encoding="utf-8")


def kept_commit(root: Path, side: str = speed.MAIN) -> str:
    """Return the commit of the kept programs of the bench for one main, or ""."""
    facts = speed.facts_of(root / "cache" / speed.STORE / side, "bench_a")
    return "" if facts is None else str(facts["commit"])


def write_result(build: Path, head: str, unusable: Sequence[str] = ()) -> None:
    """Write the result of a passed compare of the programs of a build of one commit."""
    directory = build / speed.DIRECTORY
    passed = {"bench_a": speed.digest_of(speed.Bench("bench_a", 1), directory)}
    result = {"head": head, "passed": passed, "unusable": list(unusable)}
    (directory / speed.RESULT).write_text(json.dumps(result), encoding="utf-8")


def store_cases(expect: testing.Expect) -> None:
    """Hold which programs become the ones of main."""
    with planted() as (build, root):
        directory, store = build / speed.DIRECTORY, root / "cache" / speed.STORE
        expect(
            "a landing with no compare keeps nothing",
            speed.keep_programs(build, root, "t1".__eq__, "c1") == "",
        )
        expect("and the store has no program of main", kept_commit(root) == "")
        status = speed.compare_build(build, store, host=HELD_HOST)
        expect(
            "a bench with no program of main passes, and the test is skipped",
            status == ExitCode.SKIPPED,
        )
        write_result(build, "t1")
        line = speed.keep_programs(build, root, "t1".__eq__, "c1")
        expect(
            f"the landing after it keeps its programs: {line!r}",
            line == "" and kept_commit(root) == "c1",
        )
        expect(
            "the same code needs no run and no claim",
            speed.compare_build(build, store, host=HELD_HOST) == ExitCode.OK,
        )
        write_programs(directory, "second")
        expect(
            "a bench whose claim gets no cores is not measured",
            speed.compare_build(build, store, host=HELD_HOST) == ExitCode.SKIPPED,
        )
        line = speed.keep_programs(build, root, lambda head: True, "c2")
        expect(
            f"a landing with that compare leaves the programs before, so the next landing compares with them: {line}",
            "bench_a" in line and kept_commit(root) == "c1" and kept_commit(root, speed.EARLIER) == "c1",
        )
        write_result(build, "t2")
        line = speed.keep_programs(build, root, "t1".__eq__, "c2")
        expect(
            f"a build of another commit than the accepted run is not kept: {line}",
            kept_commit(root) == "c1",
        )
        write_programs(directory, "third")
        line = speed.keep_programs(build, root, "t2".__eq__, "c2")
        expect(
            f"a program with no compare is not kept: {line}",
            "bench_a" in line and kept_commit(root) == "c1",
        )
        speed.forget_result(build)
        expect(
            "a run with no compare says nothing",
            speed.keep_programs(build, root, "t3".__eq__, "c3") == "",
        )
        expect("and it changes nothing", kept_commit(root) == "c1")
        (directory / speed.PROGRAMS).write_text("", encoding="utf-8")
        (directory / speed.RESULT).write_text('{"head": "t4", "passed": {}, "unusable": []}', encoding="utf-8")
        speed.keep_programs(build, root, "t4".__eq__, "c4")
        left = sorted(path.name for path in (store / speed.MAIN).iterdir())
        expect(f"a bench that left the build leaves the store: {left}", not left)


def older_cases(expect: testing.Expect) -> None:
    """Hold when a landing replaces the older main."""
    with planted() as (build, root):
        directory, seen = build / speed.DIRECTORY, []
        for commit, day, unusable in (
            ("c1", 100.0, ()),
            ("c2", 113.0, ()),
            ("c3", 115.0, ()),
            ("c4", 116.0, ("bench_a",)),
        ):
            write_programs(directory, commit)
            write_result(build, commit, unusable)
            speed.keep_programs(build, root, commit.__eq__, commit, day * speed.DAY_S)
            seen.append((kept_commit(root), kept_commit(root, speed.EARLIER)))
        expect(
            f"the older main stays for 14 days, and an unusable one goes at once: {seen}",
            seen == [("c1", "c1"), ("c2", "c1"), ("c3", "c3"), ("c4", "c4")],
        )


def verdict_cases(expect: testing.Expect) -> None:
    """Hold that the same programs give the same verdict with no run."""
    with planted() as (build, root):
        directory, store = build / speed.DIRECTORY, root / "cache" / speed.STORE
        write_result(build, "t1")
        speed.keep_programs(build, root, "t1".__eq__, "c1")
        write_programs(directory, "second")
        path = speed.verdict_path(build, store, speed.Bench("bench_a", 1))
        if path is None:
            expect("the verdicts have a cache", False)
            return
        path.parent.mkdir(parents=True)
        path.write_text(
            json.dumps({"exit": int(ExitCode.FINDINGS), "text": "slower"}),
            encoding="utf-8",
        )
        status = speed.compare_build(build, store, host=HELD_HOST)
        expect("a refusal stands for the same programs, with no claim", status == ExitCode.FINDINGS)
        passed = json.loads((directory / speed.RESULT).read_text(encoding="utf-8"))["passed"]
        expect("and its bench does not pass", passed == {})
        write_programs(directory, "third")
        other = speed.verdict_path(build, store, speed.Bench("bench_a", 1))
        expect("another program has no verdict yet", other != path)


def output_cases(expect: testing.Expect) -> None:
    """Hold that a landing shows the verdict of a compare without the tables of its runs, and the end of an error."""
    verdict = f"{speed.VOICE}: REFUSED, bench_a: push"
    table = [f"  row {number}" for number in range(speed.ERROR_LINES * 2)]
    output = "\n".join([*table, verdict, "Traceback", "OSError: the last line"])
    for status in (ExitCode.OK, ExitCode.FINDINGS, ExitCode.SKIPPED):
        expect(f"the exit {int(status)} shows only the verdict", speed.shown_output(status, output) == verdict)
    lines = speed.shown_output(1 + max(int(code) for code in ExitCode), output).splitlines()
    expect("an error shows the verdict first", lines[0] == verdict)
    expect("and its last line last", lines[-1] == "OSError: the last line")
    expect("with a bound on its lines", len(lines) == 1 + speed.ERROR_LINES)


def main(argv: list[str]) -> int:
    """Run each case, and return 0 when each case holds."""
    cases = (
        compare_cases,
        step_cases,
        broken_cases,
        unmeasured_cases,
        earlier_cases,
        chance_cases,
        exception_cases,
        turn_cases,
        claim_cases,
        booking_cases,
        store_cases,
        older_cases,
        verdict_cases,
        output_cases,
    )
    return testing.run(__name__.removeprefix("assay."), argv, cases)

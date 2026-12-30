"""The test of the compare of the benches of a build with the ones of main (assay.loop.speed).

`guard selftest tests.loop.test_speed` runs the test.  Each case writes one
line.  Exit 0 when each case holds, else 1.

The compare must refuse a row only when its median is past the limit and its
runs are slower than the ones of main by more than the noise.  The programs of main must change only
to a bench whose compare passed in the same run.
"""

import itertools
import json
import os
import tempfile
from collections.abc import Iterator
from contextlib import contextmanager
from pathlib import Path

from assay.core import testing
from assay.core.exit import ExitCode
from assay.loop import bench_record, speed

WORDS = 'the owner, 2026-12-29: "this price is fine"'


def record_of(side: str, order: int, p50: float, p99: float) -> bench_record.RunRecord:
    """Return a planted valid record of a run with one row."""
    report: dict[str, float | str] = {"name": "push", "p50": p50, "p99": p99, "max": p99 * 2, "cv": 0.01}
    return bench_record.RunRecord(
        f"{side}{order}", "bench_a", "/tree", "abc", "def", "host", (224,), {"cpu224": 0.0}, 1.0, 0, (report,), ()
    )


def compared(build: list[float], main: list[float] | None = None, p99: float = 200.0) -> tuple[int, list[str]]:
    """Return the count of the groups of a compare with one main, and the kinds of its slower rows.

    `build` and `main` give the p50 of each pair, and their last entry serves each pair after it.  `p99` is the one of
    the build, and main has 200 ns.
    """

    def run_one(side: str, order: int) -> bench_record.RunRecord:
        """Give the planted record of one side."""
        times = build if side == "build" else main or [100.0]
        return record_of(side, order, times[min(order, len(times)) - 1], p99 if side == "build" else 200.0)

    groups, _rows, slower = speed.compare(run_one, lambda row: speed.LIMITS_PCT[row.kind])
    return groups, [row.kind for row in slower]


def compare_cases(expect: testing.Expect) -> None:
    """Hold the refusal of a slower row, and each reason to pass."""
    step, most = speed.STEP, speed.ORDERS
    noisy = [100.0, 97.0, 103.0, 98.0, 102.0, 99.0, 101.0, 96.0, 104.0]
    expect("equal programs pass after the first pairs", compared([100.0]) == (step, []))
    expect("a p50 that is 4 % slower passes", compared([104.0]) == (step, []))
    expect("a p50 that is 6 % slower in each pair is refused", compared([106.0]) == (most, ["p50"]))
    expect("a p99 that is 9 % slower passes", compared([100.0], p99=218.0) == (step, []))
    expect("a p99 that is 12 % slower in each pair is refused", compared([100.0], p99=224.0) == (most, ["p99"]))
    expect(
        "a row that is 8 % slower is refused, also when each side changes by 4 % from run to run",
        compared([time * 1.08 for time in noisy], noisy) == (most, ["p50"]),
    )
    expect(
        "a row whose slow and fast runs mix with the ones of main passes",
        compared([112.0, 111.0, 97.0, 113.0, 98.0, 112.0, 96.0, 111.0, 112.0], noisy) == (most, []),
    )
    expect(
        "a row that is slower only in the first pairs passes after the next ones",
        compared([120.0] * step + [99.0]) == (most, []),
    )
    try:
        speed.compare(
            lambda side, order: bench_record.RunRecord(
                f"{side}{order}", "bench_a", "/tree", "abc", "def", "host", (224,), {}, 1.0, 134, (), ("exit 134",)
            ),
            lambda row: 0.0,
        )
        message = ""
    except speed.SpeedError as problem:
        message = str(problem)
    expect(f"a program that ends with an error is no pass: {message}", "gives no rows: exit 134" in message)


def earlier_cases(expect: testing.Expect) -> None:
    """Hold the compare with the older main: small losses that add up, and the limits of that side."""
    times = {speed.EARLIER: 100.0, speed.MAIN: 108.0, speed.BUILD: 112.0}
    ran: list[str] = []

    def run_one(side: str, order: int) -> bench_record.RunRecord:
        """Give the planted record of one side, and keep the order of the runs."""
        ran.append(side)
        return record_of(side, order, times[side], 200.0)

    none = speed.Exceptions({})
    _groups, _rows, slower = speed.compare(run_one, lambda row: none.limit_of("bench_a", row), speed.SETS)
    expect(
        f"a loss of 4 % beside main that makes 12 % beside the older main is refused: {[row.line() for row in slower]}",
        [(row.kind, row.beside) for row in slower] == [("p50", speed.EARLIER)],
    )
    expect(
        f"the next group runs in the turned order: {ran[:6]}",
        ran[:6] == [speed.MAIN, speed.BUILD, speed.EARLIER, speed.EARLIER, speed.BUILD, speed.MAIN],
    )
    row = speed.Row("push", "p99", (100.0,), (110.0,), speed.EARLIER)
    expect("the limit beside the older main is two times the usual one", none.limit_of("bench_a", row) == 20.0)
    small = speed.read_exceptions(f"bench_a | push | p99 | 12 | {WORDS}", ())
    expect("a smaller exception does not lower that limit", small.limit_of("bench_a", row) == 20.0)


def chance_cases(expect: testing.Expect) -> None:
    """Hold the rank test against the count of each order of the runs."""
    slow, fast = [4.0, 5.0, 6.0], [1.0, 2.0, 3.0]
    expect("one order of 20 puts each run of the build behind main", speed.chance_of(fast, slow) == 1 / 20)
    expect("each order is as good as the best one of main", speed.chance_of(slow, fast) == 1.0)
    counts = [0] * 26
    for places in itertools.combinations(range(10), 5):
        rest = [place for place in range(10) if place not in places]
        counts[sum(first > second for first in places for second in rest)] += 1
    expect("the count of the orders agrees with each order of 5 and 5", counts == [speed.orders_of(k, 5, 5) for k in range(26)])


def refused(text: str) -> bool:
    """Tell if the reader refuses a text of the exceptions."""
    try:
        speed.read_exceptions(text, ())
    except speed.SpeedError:
        return True
    return False


def exception_cases(expect: testing.Expect) -> None:
    """Hold the limit of an exception, its one use, and the refusal of each wrong line."""
    line = f"bench_a | push | p50 | 12 | {WORDS}"
    row = speed.Row("push", "p50", (100.0,), (110.0,))
    found = speed.read_exceptions(f"# a comment\n{line}\n", ())
    expect("an exception raises the limit of its row", found.limit_of("bench_a", row) == 12.0)
    expect("an exception holds for its own bench only", found.limit_of("bench_b", row) == speed.LIMITS_PCT["p50"])
    used = speed.read_exceptions(line, (line,))
    expect("a line that main had before does not count again", used.limit_of("bench_a", row) == speed.LIMITS_PCT["p50"])
    wrong = {
        "no words of the owner": "bench_a | push | p50 | 12 | it is fine",
        "an unknown kind": f"bench_a | push | max | 12 | {WORDS}",
        "a percent that is no number": f"bench_a | push | p50 | much | {WORDS}",
        "a percent at the limit": f"bench_a | push | p50 | 5 | {WORDS}",
        "too few fields": f"bench_a | push | {WORDS}",
    }
    for label, text in wrong.items():
        expect(f"the reader refuses a line with {label}", refused(text))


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


def landed(build: Path, root: Path, commit: str, day: float) -> str:
    """Give the result of a passed compare to the programs of the build, and keep them as a landing of a day does."""
    directory = build / speed.DIRECTORY
    digest = speed.digest_of(speed.Bench("bench_a", 1), directory)
    (directory / speed.RESULT).write_text(json.dumps({"bench_a": digest}), encoding="utf-8")
    return speed.keep_programs(build, root, commit, day * speed.DAY_S)


def store_cases(expect: testing.Expect) -> None:
    """Hold which programs become the ones of main."""
    with planted() as (build, root):
        directory, store = build / speed.DIRECTORY, root / "cache" / speed.STORE
        expect("a landing with no compare keeps nothing", speed.keep_programs(build, root, "c1") == "")
        expect("and the store has no program of main", kept_commit(root) == "")
        status = speed.compare_build(build, store)
        expect("a bench with no program of main passes, and the test is skipped", status == ExitCode.SKIPPED)
        line = speed.keep_programs(build, root, "c1")
        expect(f"the landing after it keeps its programs: {line!r}", line == "" and kept_commit(root) == "c1")
        expect("the same code needs no run", speed.compare_build(build, store) == ExitCode.OK)
        write_programs(directory, "second")
        line = speed.keep_programs(build, root, "c2")
        expect(f"a program with no compare is not kept: {line}", "bench_a" in line and kept_commit(root) == "c1")
        speed.forget_result(build)
        expect("a run with no compare says nothing", speed.keep_programs(build, root, "c3") == "")
        expect("and it changes nothing", kept_commit(root) == "c1")


def older_cases(expect: testing.Expect) -> None:
    """Hold when a landing replaces the older main."""
    with planted() as (build, root):
        directory, seen = build / speed.DIRECTORY, []
        for commit, day in (("c1", 100.0), ("c2", 113.0), ("c3", 115.0), ("c4", 116.0)):
            write_programs(directory, commit)
            landed(build, root, commit, day)
            seen.append((kept_commit(root), kept_commit(root, speed.EARLIER)))
        expect(
            f"the older main stays for 14 days, and main moves with each landing: {seen}",
            seen == [("c1", "c1"), ("c2", "c1"), ("c3", "c3"), ("c4", "c3")],
        )


def main(argv: list[str]) -> int:
    """Run each case, and return 0 when each case holds."""
    cases = (compare_cases, earlier_cases, chance_cases, exception_cases, store_cases, older_cases)
    return testing.run(__name__.removeprefix("assay."), argv, cases)

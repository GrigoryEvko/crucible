"""The test of the measurements of the benches: their writer, and the compare of two of them (assay.loop.bench_rows).

`guard selftest tests.loop.test_bench_rows` runs the test.  Each case writes one line.  Exit 0 when each case holds,
else 1.

The planted measurements stand in the database of a throwaway work directory, and their commits in a throwaway
repository with planted times.  No case reads the database of the host.
"""

import tempfile
from dataclasses import replace
from pathlib import Path

from assay.core import git, testing
from assay.loop import bench_rows, database, machine, metrics

DAY_S = 86400
HOST = replace(machine.read_machine(), host="near", cores=8)
OTHER_HOST = replace(HOST, host="far")
SUITE = "planted"
CONDITION = "8 planted cores"


def row(median: float, spread: float = 0.0, name: str = "cell", kind: str = "peak") -> database.BenchRow:
    """Return a row of five runs around a median."""
    return database.BenchRow(name, kind, "bytes", median, median - spread, median + spread, 5)


def measurement(commit: str, moment: str, *rows: database.BenchRow, host: str = "near") -> bench_rows.Measurement:
    """Return a measurement of a commit."""
    facts: dict[str, str | int] = {"host": host, "cpu_model": "planted", "cores": 8, "kernel": "1.0"}
    run = database.BenchRun(SUITE, moment, commit, "", CONDITION)
    return bench_rows.Measurement(run, facts, {(item.name, item.kind): item for item in rows})


def choice_cases(expect: testing.Expect) -> None:
    """Hold which two measurements a compare takes."""
    times = {name: day * DAY_S for name, day in (("old", 10), ("week", 20), ("near", 24), ("last", 27))}
    every = [measurement(name, f"t{index}", row(1)) for index, name in enumerate(("last", "old", "near", "week"))]

    def names(
        measurements: list[bench_rows.Measurement], before: int | None = None, held: dict[str, int] | None = None
    ) -> tuple[str, str]:
        """Return the two commits of a compare, with "" for a side that does not exist."""
        pair = bench_rows.chosen(measurements, times if held is None else held, before)
        return tuple(item.run.commit_id if item is not None else "" for item in pair)  # type: ignore[return-value]

    expect("the earlier commit is the last one of seven days before", names(every) == ("week", "last"))
    expect("a date takes the last commit before it", names(every, 20 * DAY_S) == ("old", "last"))
    close = [item for item in every if item.run.commit_id in ("near", "last")]
    expect("with no commit of seven days before, it is the first one", names(close) == ("near", "last"))
    expect("one commit has no earlier one", names(close[:1]) == ("", "last"))
    expect("no measurement gives no side", names([]) == ("", ""))
    held = {name: moment for name, moment in times.items() if name != "last"}
    expect("a commit that the revision lacks does not count", names(every, held=held) == ("old", "near"))
    far = [*close, measurement("week", "t9", row(1), host="far")]
    expect("a measurement of a different host does not count", names(far) == ("near", "last"))
    again = [*close, measurement("near", "t8", row(2))]
    earlier, _ = bench_rows.chosen(again, times)
    expect("a commit with two measurements gives the last one", earlier is not None and earlier.run.time == "t8")
    trial = row(3)._replace(runs=1)
    found = bench_rows.chosen([*close, measurement("near", "t9", trial), measurement("last", "t9", trial)], times)
    expect(
        "a later trial of fewer runs replaces no measurement of its commit, on neither side",
        [item.runs if item is not None else 0 for item in found] == [5, 5],
    )


def difference_cases(expect: testing.Expect) -> None:
    """Hold when two rows are level, and the lines of a compare."""
    for title, earlier, later, is_level in (
        ("ranges that meet are level", row(100, 10), row(115, 5), True),
        ("ranges that do not meet differ", row(100, 2), row(110, 2), False),
        ("less than the floor is level", row(1000), row(1015), True),
        ("a fall differs as a rise does", row(110, 2), row(100, 2), False),
        ("two zeros are level", row(0), row(0), True),
        ("a rise from zero differs", row(0), row(5), False),
    ):
        expect(title, bench_rows.Difference(earlier, later).is_level == is_level)
    mib = bench_rows.MIB
    first = measurement("a" * 40, "t1", row(100 * mib), row(7, name="left"), row(5, kind="held"))
    second = measurement("b" * 40, "t2", row(150 * mib, mib), row(7, name="added"), row(5, kind="held"))
    lines = bench_rows.compare_lines(first, second, is_every=False)
    text = "\n".join(lines)
    expect(
        f"the lines give the change in MiB, the count of the level rows, and the rows of one side alone: {lines}",
        "+50.0%" in text
        and "100.0 MiB n=5  ->  150.0 (149.0 to 151.0) MiB n=5" in text
        and "1 rows differ, and 1 are level" in text
        and "only earlier: left peak" in text
        and "only later: added peak" in text
        and "held" not in text,
    )
    expect("--all gives the level rows too", "held" in "\n".join(bench_rows.compare_lines(first, second, True)))
    for title, earlier, later, change in (
        ("a rise from zero has no share", row(0), row(5), "from 0"),
        ("two level rows have no change", row(100, 10), row(115, 5), "level"),
        ("a fall has its sign", row(200), row(100), "-50.0%"),
    ):
        found = bench_rows.Difference(earlier, later).change
        expect(f"{title}: {found}", found == change)
    other = replace(second, run=replace(second.run, program="0123456789abcdef"))
    warned = [line for line in bench_rows.compare_lines(first, other, False) if "programs differ" in line]
    expect(f"a compare of two programs says it: {warned}", len(warned) == 1)
    expect("a compare of one program does not", "programs differ" not in text)


def refusal_of(work: Path, commit: str, moment: str, rows: list[database.BenchRow]) -> str:
    """Return the text of the error of keep(), or "" when it writes the measurement."""
    try:
        bench_rows.keep(SUITE, commit, moment, CONDITION, rows, work=work, machine=HOST)
    except (database.DatabaseError, ValueError) as problem:
        return str(problem)
    return ""


def keep_cases(expect: testing.Expect) -> None:
    """Hold the writer, and the whole way from two commits of a repository to their compare."""
    with git.scratch_repository({"a.txt": b"a\n"}) as root, tempfile.TemporaryDirectory(prefix="work-") as text:
        work = Path(text)
        first = git.commit_all(root, "The first commit")
        expect("no measurement gives no line", bench_rows.compare(root, "HEAD", SUITE, None, False, work) == [])
        rows = [bench_rows.summed("cell", "peak", "bytes", [3.0, 1.0, 2.0])]
        expect(f"a row is the median, the least and the most of its runs: {rows}", rows[0][3:] == (2.0, 1.0, 3.0, 3))
        expect("the writer takes a measurement", refusal_of(work, first, "2026-12-30T10:00:00Z", rows) == "")
        said = refusal_of(work, first, "2026-12-30T10:00:00Z", rows)
        expect(f"it refuses the same suite, time and commit: {said}", "UNIQUE" in said)
        expect("it refuses a short name of a commit", "whole name" in refusal_of(work, first[:12], "later", rows))
        expect("it refuses a measurement with no row", "one row or more" in refusal_of(work, first, "later", []))
        alone = bench_rows.compare(root, "HEAD", SUITE, None, False, work)
        expect(f"one measurement gives its rows: {alone}", "only one measurement" in alone[0] and len(alone) == 2)
        (root / "b.txt").write_text("b\n", encoding="utf-8")
        second = git.commit_all(root, "The second commit")
        for moment, commit, host in (("t2", second, HOST), ("t3", second, OTHER_HOST), ("t4", "c" * 40, HOST)):
            bench_rows.keep(SUITE, commit, moment, CONDITION, [row(9)], "jemalloc 5", work, host)
        bench_rows.keep("other", second, "t5", CONDITION, [row(1)], work=work, machine=HOST)
        found = bench_rows.measurements_of(root, "HEAD", SUITE, work)
        expect(f"the reader gives each measurement of the suite: {len(found)}", len(found) == 4)
        held = bench_rows.commit_times(root, "HEAD", [item.run.commit_id for item in found])
        expect("only the commits of the revision have a time", set(held) == {first, second})
        newest = next(item for item in found if item.run.time == "t2")
        expect(
            f"a measurement comes back with its run, its host and its rows: {newest}",
            newest.run == database.BenchRun(SUITE, "t2", second, "jemalloc 5", CONDITION)
            and newest.facts["host"] == "near"
            and newest.rows == {("cell", "peak"): row(9)},
        )


def damage_cases(expect: testing.Expect) -> None:
    """Hold the error of a damaged file of a revision."""
    with git.scratch_repository({"a.txt": b"a\n"}) as root, tempfile.TemporaryDirectory(prefix="work-") as work:
        git.commit_all(root, "The first commit")
        name = f"{metrics.FOLDER}/2026-12/30/2026-12-30T100000Z-aaaaaaaaaaaa{metrics.SUFFIX}"
        damaged = git.replaced_commit(root, git.head(root), {name: b"no database"})
        try:
            bench_rows.measurements_of(root, damaged, SUITE, Path(work))
            said = ""
        except bench_rows.BenchRowsError as problem:
            said = str(problem)
        expect(f"a damaged file gives an error: {said}", "do not read" in said)


def main(argv: list[str]) -> int:
    """Run each group of cases, and return 0 when each case holds."""
    groups = (choice_cases, difference_cases, keep_cases, damage_cases)
    return testing.run(__name__.removeprefix("assay."), argv, groups)

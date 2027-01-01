"""bench_rows — the measurements of the benches that no landing makes: their writer, and the compare of two of them.

usage: loop metrics --bench SUITE [--before DATE] [--all] [--revision REVISION]

Write
    keep() writes one measurement into the database of the gate (the tables bench_runs and bench_rows of
    assay.loop.database).  `loop beside` calls it, and so does each other command that measures a bench outside of a
    landing.  The second landing of this host after the measurement carries the rows into test/metrics: they stand in
    the file of the first one, and a landing adds the file of the landing before it (assay.loop.metrics).  The compare
    also reads the database of the host, so it sees the rows at once there.  A host that lands nothing keeps its rows in
    its own database.  That database stands under $XDG_CACHE_HOME, and $CRUCIBLE_CACHE_DIR does not move it.

Compare
    The command reads the measurements of a suite from the files of REVISION and from the database of this host.  It
    compares two of them:
      later     the measurement of the last commit
      earlier   the measurement of the last commit before DATE, such as 2026-12-30.  With no DATE, it is the last one
                that is DAYS or more older than the later commit.  When no commit is that old, it is the first one
    The time of a measurement is the time of its commit, because a commit can get its measurement later.  Only the
    commits that REVISION holds count, and the two measurements come from one host.  A commit with more than one
    measurement gives the one with the most runs, and of two with as many runs the last one.  So a trial of few runs
    replaces no longer measurement of its commit.

Difference
    A row holds the median, the least and the most of its runs, and the count of the runs, which each line prints as n.
    Two rows are level when the two ranges meet, or when the medians differ by less than FLOOR_PCT of the larger one.
    The command prints each row that differs, and the count of the level ones.  With --all it prints each row.  It gives
    no verdict, because a unit does not tell if a smaller value is better.  A change from zero has no percent, so its
    line says "from 0".

    The numbers also depend on the program that measures.  When the two measurements have different programs, a line
    says so, because a changed program can look like a changed code.

Exit 0 when the command compared two measurements or found only one, and 1 when it found none.

`guard selftest tests.loop.test_bench_rows` does the test of the module.
"""

from __future__ import annotations

import sqlite3
import statistics
from collections.abc import Mapping, Sequence
from dataclasses import dataclass
from pathlib import Path

from assay.core import cache, git
from assay.loop import database, metrics
from assay.loop import history as loop_history
from assay.loop.machine import Machine, read_machine

# The work directory of the gate of this host, in the work root of the cache.
GATE_WORK = "land"
# The days between the two measurements of a compare with no DATE, and the seconds of one day.
DAYS = 7
DAY_S = 86400
# The difference of two medians in percent of the larger one that stays level.
FLOOR_PCT = 2.0
# The facts of a host that the two measurements of a compare share.
HOST_FACTS = ("host", "cpu_model", "cores")
MIB = 1 << 20
SHORT_COMMIT = 12


class BenchRowsError(Exception):
    """A revision does not read, or its rows do not."""


@dataclass(frozen=True, slots=True)
class Measurement:
    """One kept measurement: its run, the facts of its host by their name, and its rows by their name and kind."""

    run: database.BenchRun
    facts: Mapping[str, str | int]
    rows: Mapping[tuple[str, str], database.BenchRow]

    @property
    def host(self) -> tuple[str | int, ...]:
        """Return the facts that two measurements of a compare share."""
        return tuple(self.facts[name] for name in HOST_FACTS)

    @property
    def runs(self) -> int:
        """Return the fewest runs of a row, or 0 for a measurement with no row."""
        return min((row.runs for row in self.rows.values()), default=0)


@dataclass(frozen=True, slots=True)
class Difference:
    """One row of a compare: the earlier and the later numbers, and if they are level (the difference)."""

    earlier: database.BenchRow
    later: database.BenchRow

    @property
    def is_level(self) -> bool:
        """Tell if the ranges meet, or the medians are as good as equal."""
        if self.earlier.least <= self.later.most and self.later.least <= self.earlier.most:
            return True
        larger = max(abs(self.earlier.median), abs(self.later.median))
        return abs(self.later.median - self.earlier.median) * 100 < FLOOR_PCT * larger

    @property
    def change(self) -> str:
        """Return the change for a person: level, the change of the median in percent, or that it starts from zero."""
        if self.is_level:
            return "level"
        if self.earlier.median == 0:
            return "from 0"
        return f"{(self.later.median - self.earlier.median) * 100 / self.earlier.median:+.1f}%"


# ── Write ──────────────────────────────────────────────────────────────────


def gate_work() -> Path:
    """Return the work directory of the gate of this host, whose database a landing reads."""
    return cache.work_root() / GATE_WORK


def summed(name: str, kind: str, unit: str, values: Sequence[float]) -> database.BenchRow:
    """Return the row of the values of some runs: their median, their least, their most and their count.

    Raises:
        statistics.StatisticsError: If there is no value
    """
    return database.BenchRow(name, kind, unit, statistics.median(values), min(values), max(values), len(values))


def keep(
    suite: str,
    commit: str,
    time: str,
    condition: str,
    rows: Sequence[database.BenchRow],
    versions: str = "",
    work: Path | None = None,
    machine: Machine | None = None,
    program: str = "",
) -> None:
    """Write one measurement of a suite into the database of the gate of this host (the write).

    Two sides of one hold of the host are two calls with the same suite and time, and a different commit.

    Args:
        suite: The name of the suite, such as beside
        commit: The whole name of the commit of the measured code.  The caller makes sure that the tree of the program
            has no other change
        time: The start of the measurement, as loop_history.iso_now() gives it
        condition: How the run held the host.  It names no tree, no path of a home directory and no user
        rows: The numbers, with one row for each name and kind
        versions: The name and the version of each reference, or "" for a suite with none
        work: The work directory of the gate, or None for the one of this host.  A test gives a directory of its own
        machine: The facts of the host, or None to read them
        program: The digest of the sources of the program, or "" for a suite that gives none

    Raises:
        database.DatabaseError: If the database cannot be written, or it holds this measurement
        ValueError: If the commit is no whole name, or there is no row
    """
    run = database.BenchRun(suite, time, commit, versions, condition, program)
    facts = machine or read_machine()
    database.add_bench_run(work or gate_work(), run, facts, rows, loop_history.iso_now())


# ── Read ───────────────────────────────────────────────────────────────────


def read_measurements(connection: sqlite3.Connection, suite: str) -> list[Measurement]:
    """Return each measurement of a suite in one database, or none from a database with no such table.

    Complexity: linear in the rows of the suite.

    Raises:
        sqlite3.Error: If a query fails
    """
    if not metrics.has_table(connection, "main", "bench_runs"):
        return []
    facts = tuple(database.FACT_TYPES)
    query = (
        f"SELECT bench_runs.id, {', '.join(database.BENCH_RUN_COLUMNS)}, "
        f"{', '.join(f'machines.{name}' for name in facts)} FROM bench_runs "
        "JOIN machines ON machines.id = bench_runs.machine WHERE suite = ? ORDER BY time"
    )
    found: list[Measurement] = []
    width = len(database.BENCH_RUN_COLUMNS)
    for number, *values in connection.execute(query, (suite,)).fetchall():
        rows = connection.execute(
            f"SELECT {', '.join(database.BENCH_ROW_COLUMNS)} FROM bench_rows WHERE bench_run = ? ORDER BY name, kind",
            (number,),
        )
        held = {(row.name, row.kind): row for row in map(database.BenchRow._make, rows)}
        run = database.BenchRun(*values[:width])
        found.append(Measurement(run, dict(zip(facts, values[width:], strict=True)), held))
    return found


def measurements_of(root: Path, revision: str, suite: str, work: Path) -> list[Measurement]:
    """Return each measurement of a suite in the files of a revision and in the database of this host, one time each.

    Complexity: linear in the bytes of the files of test/metrics, one day at a time.

    Raises:
        BenchRowsError: If a file or the database does not read
    """
    found: dict[tuple[str, str], Measurement] = {}
    try:
        for images in metrics.day_images(root, revision):
            for image in images:
                with metrics.database_of(image) as part:
                    found.update({(item.run.time, item.run.commit_id): item for item in read_measurements(part, suite)})
        if (work / database.FILE_NAME).exists():
            with database.opened(work) as whole:
                found.update({(item.run.time, item.run.commit_id): item for item in read_measurements(whole, suite)})
    except (git.GitError, database.DatabaseError, sqlite3.Error) as problem:
        raise BenchRowsError(f"the measurements of {suite} do not read: {problem}") from None
    return list(found.values())


def commit_times(root: Path, revision: str, commits: Sequence[str]) -> dict[str, int]:
    """Return the time in seconds since 1970 of each commit that a revision holds (the compare).

    Complexity: two calls of git for each commit.

    Raises:
        git.GitError: If git fails
    """
    held = [
        name
        for name in dict.fromkeys(commits)
        if git.resolve(root, name) is not None and git.is_ancestor(root, name, revision)
    ]
    return {name: int(git.run(root, "show", "-s", "--format=%ct", name).decode().strip()) for name in held}


# ── Compare ────────────────────────────────────────────────────────────────


def chosen(
    measurements: Sequence[Measurement], times: Mapping[str, int], before: int | None = None
) -> tuple[Measurement | None, Measurement | None]:
    """Return the earlier and the later measurement of a compare, or None for a side that does not exist (the compare).

    Args:
        measurements: Each measurement of the suite
        times: The time of each commit that counts
        before: The time in seconds since 1970 below which the earlier commit stands, or None for DAYS
    """
    counted = [item for item in measurements if item.run.commit_id in times]
    # The last measurement of a commit in this order is the one that counts.
    counted.sort(key=lambda item: (times[item.run.commit_id], item.run.commit_id, item.runs, item.run.time))
    if not counted:
        return None, None
    later = counted[-1]
    last = times[later.run.commit_id]
    others = [item for item in counted if item.host == later.host and item.run.commit_id != later.run.commit_id]
    if not others:
        return None, later
    limit = last - DAYS * DAY_S + 1 if before is None else before
    old = [item for item in others if times[item.run.commit_id] < limit]
    if old:
        return old[-1], later
    first = others[0].run.commit_id
    return [item for item in others if item.run.commit_id == first][-1], later


def differences(earlier: Measurement, later: Measurement) -> list[Difference]:
    """Return the pair of each row that both measurements hold, in the order of the names and the kinds."""
    return [Difference(earlier.rows[key], row) for key, row in sorted(later.rows.items()) if key in earlier.rows]


def shown_unit(row: database.BenchRow) -> str:
    """Return the unit of a row for a person.  Bytes come in MiB."""
    return "MiB" if row.unit == "bytes" else row.unit


def numbers(row: database.BenchRow) -> str:
    """Return the numbers of a row in the unit of shown_unit(): the median, and the range of its runs when it has one."""
    scale = float(MIB) if row.unit == "bytes" else 1.0
    median, least, most = (f"{value / scale:.1f}" for value in (row.median, row.least, row.most))
    return median if least == most else f"{median} ({least} to {most})"


def shown(row: database.BenchRow) -> str:
    """Return the numbers, the unit and the count of the runs of a row for a person."""
    return f"{numbers(row)} {shown_unit(row)} n={row.runs}"


def describe(measurement: Measurement) -> str:
    """Return the line of one measurement: its commit, its start, its host and its condition."""
    run, facts = measurement.run, measurement.facts
    return (
        f"{run.commit_id[:SHORT_COMMIT]}, measured {run.time} on {facts['host']} ({facts['cpu_model']}, "
        f"{facts['cores']} cores, kernel {facts['kernel']}), {run.condition}"
        + (f", with {run.versions}" if run.versions else "")
    )


def compare_lines(earlier: Measurement, later: Measurement, is_every: bool) -> list[str]:
    """Return the lines of a compare (the difference).  Complexity: linear in the rows."""
    pairs = differences(earlier, later)
    unlike = [pair for pair in pairs if not pair.is_level]
    lines = [f"earlier: {describe(earlier)}", f"later:   {describe(later)}"]
    if earlier.run.program != later.run.program:
        names = " and ".join(item.run.program or "unknown" for item in (earlier, later))
        lines.append(f"the two programs differ ({names}), so a row can differ with no change of the measured code")
    for pair in pairs if is_every else unlike:
        name = f"{pair.later.name}  {pair.later.kind}"
        lines.append(f"{pair.change:>8}  {name:<58}  {shown(pair.earlier)}  ->  {shown(pair.later)}")
    lines.append(f"{len(unlike)} rows differ, and {len(pairs) - len(unlike)} are level")
    for title, rows in (
        ("only earlier", earlier.rows.keys() - later.rows.keys()),
        ("only later", later.rows.keys() - earlier.rows.keys()),
    ):
        if rows:
            lines.append(f"{title}: {', '.join(' '.join(key) for key in sorted(rows))}")
    return lines


def compare(
    root: Path, revision: str, suite: str, before: int | None, is_every: bool, work: Path | None = None
) -> list[str]:
    """Return the lines of the compare of a suite, or no line when REVISION holds no measured commit (the compare).

    Raises:
        BenchRowsError: If the measurements do not read
        git.GitError: If git fails
    """
    found = measurements_of(root, revision, suite, work or gate_work())
    times = commit_times(root, revision, [item.run.commit_id for item in found])
    earlier, later = chosen(found, times, before)
    if later is None:
        return []
    if earlier is None:
        rows = [f"{row.name}  {row.kind}  {shown(row)}" for _, row in sorted(later.rows.items())]
        return [f"only one measurement: {describe(later)}", *rows]
    return compare_lines(earlier, later, is_every)

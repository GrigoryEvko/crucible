"""The test of the speed of the reserved cores and of the note of a slow run (assay.loop.core_times).

`guard selftest tests.loop.test_core_times` runs the test.  Each case writes one line.  Exit 0 when each case holds,
else 1.

The reports and the speeds are planted ones, and the database stands in a throwaway work directory.  No case reads the
database of the host, which $XDG_CACHE_HOME moves and $CRUCIBLE_CACHE_DIR does not.
"""

import contextlib
import dataclasses
import io
import json
import os
import sqlite3
import tempfile
from dataclasses import replace
from pathlib import Path
from unittest import mock

from assay.core import testing
from assay.loop import bench, bench_nodes, bench_record, core_times, database, machine, metrics
from assay.loop.bench_groups import Share
from assay.loop.database import CoreTime
from assay.readers import bench as bench_reader

# A report of a quiet core: 2 GHz and 4 adds in one cycle are 125 ps for each add.
QUIET = bench_reader.Report(
    "row", 100.0, 10.0, 12.0, 20.0, 0.1, 1e6, 0.0,
    control_readings=41.0, core_ghz=2.0, adds_per_cycle=4.0, memory_ns=120.0, cpu=226.0, cpu_count=1.0,
)  # fmt: skip
USUAL = CoreTime(2.0, 125.0, 120.0)
SETTINGS = "kernel=1.0, numa_balancing=0"


def times_cases(expect: testing.Expect) -> None:
    """Hold the speed of each core that the reports of a run give."""
    faster = replace(QUIET, core_ghz=2.5, memory_ns=100.0)
    slower = replace(QUIET, adds_per_cycle=2.0, memory_ns=200.0)
    found = core_times.times_of([QUIET, faster, slower])
    expect(
        f"a run gives the best clock, the best add and the median read of its reports: {found}",
        found == {226: CoreTime(2.5, 100.0, 120.0)},
    )
    other = replace(QUIET, cpu=228.0)
    expect("each core has a speed of its own", list(core_times.times_of([other, QUIET])) == [226, 228])
    for title, report in (
        ("a report with no control", replace(QUIET, control_readings=0.0)),
        ("a report whose thread could use two CPUs", replace(QUIET, cpu_count=2.0)),
        ("a report with no CPU", replace(QUIET, cpu=-1.0)),
        ("a report of an older build, with no count of its CPUs", replace(QUIET, cpu_count=0.0)),
        ("a report with no calibration of its clock", replace(QUIET, core_ghz=0.0)),
    ):
        expect(f"{title} gives no speed", core_times.times_of([report]) == {})


def slow_cases(expect: testing.Expect) -> None:
    """Hold which run is slow as a whole beside the last runs of its core."""
    earlier = [USUAL] * core_times.LEAST_RUNS
    lucky = [*earlier, USUAL._replace(memory_ns=58.0)]
    for title, now, runs, words in (
        ("a usual run has no note", USUAL, earlier, ()),
        ("a step of the clock is no slow core", USUAL._replace(add_ps=126.4), earlier, ()),
        ("a slow memory has a note", USUAL._replace(memory_ns=210.0), earlier, ("the memory was slow", "210 ns")),
        ("a slow add has a note with both clocks", CoreTime(1.6, 156.0, 120.0), earlier, ("the core was slow", "1.60")),
        ("one lucky reading does not make a usual run slow", USUAL, lucky, ()),
        ("a fast memory has no note", USUAL._replace(memory_ns=65.0), earlier, ()),
        ("too few runs give no answer, and the note says it", USUAL, earlier[1:], ("4 of the 5 earlier runs",)),
    ):
        notes = core_times.slow_notes(226, now, runs)
        expect(f"{title}: {notes}", len(notes) == bool(words) and all(word in notes[0] for word in words))
    both = core_times.slow_notes(226, CoreTime(1.0, 250.0, 400.0), earlier)
    expect("a run with a slow core and a slow memory has two notes", len(both) == 2)


def drift_cases(expect: testing.Expect) -> None:
    """Hold the note of a host that is slower in its later runs."""
    usual, slow = [USUAL] * core_times.REFERENCE_RUNS, [USUAL._replace(memory_ns=210.0)] * core_times.REFERENCE_RUNS
    notes = core_times.drift_notes(226, [*slow, *usual])
    expect(f"a slower host has a note: {notes}", len(notes) == 1 and "210 ns" in notes[0] and "120 ns" in notes[0])
    expect("a faster host has none", core_times.drift_notes(226, [*usual, *slow]) == [])
    expect("an equal host has none", core_times.drift_notes(226, [*usual, *usual]) == [])
    least = core_times.LEAST_RUNS
    expect("ten runs are enough", len(core_times.drift_notes(226, [*slow[:least], *usual[:least]])) == 1)
    expect("nine runs give no answer", core_times.drift_notes(226, [*slow[: least - 1], *usual[:least]]) == [])


def place_in(work: str) -> core_times.Place:
    """Return the place of a run that counts, with its database in a work directory."""
    return core_times.Place(Path(work), "near", SETTINGS, "run", "2026-12-31T10:00:00Z", True)


def judged(place: core_times.Place, memory_ns: float = 120.0) -> tuple[str, ...]:
    """Judge one run with a time of a memory read at a place."""
    return core_times.judged([replace(QUIET, memory_ns=memory_ns)], place)


def store_cases(expect: testing.Expect) -> None:
    """Hold the whole way of some runs through the database."""
    with tempfile.TemporaryDirectory(prefix="core-times-") as text:
        place = place_in(text)
        first = [judged(place) for _ in range(core_times.LEAST_RUNS)]
        expect(
            f"the first runs of a core say that it has no reference: {first[0]}",
            all(len(notes) == 1 and "earlier runs that its reference needs" in notes[0] for notes in first),
        )
        expect("then a usual run has no note", judged(place) == ())
        slow = judged(place, 210.0)
        expect(f"and a slow run has one: {slow}", len(slow) == 1 and "the memory was slow" in slow[0])
        for title, other in (
            ("other settings of the kernel", replace(place, settings="kernel=1.0, numa_balancing=1", counts=False)),
            ("a different host", replace(place, host="far", counts=False)),
        ):
            notes = [judged(other, 210.0) for _ in range(core_times.LEAST_RUNS + 1)]
            expect(f"{title} start again with no reference", len(notes[0]) == 1 and "0 of the 5" in notes[0][0])
            expect("and a run that does not count writes no speed", notes[-1] == notes[0])
        with database.opened(Path(text)) as connection:
            count = connection.execute("SELECT count(*) FROM core_times").fetchone()[0]
        expect(f"each run that counts has one row: {count}", count == core_times.LEAST_RUNS + 2)
    with tempfile.TemporaryDirectory(prefix="core-times-") as text:
        first_note = judged(replace(place_in(text), counts=False))
        is_empty = not list(Path(text).iterdir())
        expect("a run that does not count makes no database", is_empty and "0 of the 5" in first_note[0])


def slower_host_cases(expect: testing.Expect) -> None:
    """Hold that a host that gets slower for good always has a note until each kept run is a slow one.

    The reference follows the host, after a short and after a long history.  At the run where the slow speed gets the
    reference, the note of the slower host must be there.
    """
    for usual_runs in (core_times.LEAST_RUNS, core_times.HISTORY_RUNS):
        with tempfile.TemporaryDirectory(prefix="core-times-") as text:
            place = place_in(text)
            for _ in range(usual_runs):
                judged(place)
            notes = [judged(place, 210.0) for _ in range(2 * core_times.HISTORY_RUNS)]
        is_slow = [any("the memory was slow" in note for note in found) for found in notes]
        has_drift = [any("the host is slower" in note for note in found) for found in notes]
        change = is_slow.index(False)
        expect(
            f"after {usual_runs} usual runs, a slower host is slow for {change} runs, and then it is the reference",
            0 < change <= core_times.REFERENCE_RUNS // 2 + 1 and not any(is_slow[change:]),
        )
        last = len(has_drift) - has_drift[::-1].index(True)
        expect(
            f"each run up to run {last} has a note, and no later one",
            last > change and all(notes[:last]) and not any(notes[last:]),
        )


def home_cases(expect: testing.Expect) -> None:
    """Hold that the speeds of a host stay on it: no file of test/metrics has their table."""
    with contextlib.closing(sqlite3.connect(":memory:", autocommit=True)) as part:
        metrics.write_part_schema(part)
        held = [name for name in ("bench_runs", "core_times") if metrics.has_table(part, "main", name)]
    expect(
        f"a file of test/metrics has the measurements of the benches and not these speeds: {held}",
        held == ["bench_runs"],
    )


def count_cases(expect: testing.Expect) -> None:
    """Hold which runs count for a reference."""
    for title, reasons, cores, share, does_count in (
        ("a usable run on one core counts", (), (226,), "turn", True),
        ("a run with a reason does not", ("steal",), (226,), "turn", False),
        ("a run on two cores does not", (), (226, 228), "turn", False),
        ("a run that shares its L3 groups does not", (), (226,), bench_record.SHARE_SHARED, False),
    ):
        expect(title, core_times.does_count(reasons, cores, share) == does_count)


def run_cases(expect: testing.Expect) -> None:
    """Hold the notes in the record of a run of `loop bench`, with a planted program on a core of this process.

    The steal ticks of the core are planted too, because a run that lost time to the host writes no speed.
    """
    core = min(os.sched_getaffinity(0))
    fields = {**dataclasses.asdict(QUIET), "cpu": core}
    with tempfile.TemporaryDirectory(prefix="core-times-") as text:
        work = Path(text)
        gate = work / "gate"
        gate.mkdir()
        reserved = bench.Reserved((core,), "isolated")
        where = bench.Placement((core,), reserved, (), order=(core,), share=Share.TURN)

        def run(
            memory_ns: float, gate_work: Path | None = gate, place: bench.Placement = where, steal_ticks: int = 0
        ) -> tuple[str, ...]:
            """Run a program that prints one report, and return the notes of its record on the speed of the core.

            The core loses `steal_ticks` ticks to the host in the run.
            """
            tail = work / "tail"
            report = json.dumps([{**fields, "memory_ns": memory_ns}])
            tail.write_text(f"{bench_reader.MARKER}\n{report}\n", encoding="utf-8")
            said = io.StringIO()
            ticks = mock.patch.object(bench, "read_steals", side_effect=[{core: 0}, {core: steal_ticks}])
            with contextlib.redirect_stdout(said), contextlib.redirect_stderr(said), ticks:
                record = bench.run_placed(
                    ("/bin/cat", str(tail)),
                    place,
                    "planted",
                    Path("/bin/cat"),
                    work,
                    work / "runs",
                    gate_work=gate_work,
                )
            kept = bench_record.read_record(record.run, work / "runs")
            return tuple(note for note in kept.notes if "reference" in note or "whole run" in note)

        kind = f"{machine.kernel_settings()}, memory={where.memory}"
        speeds = {core: USUAL}
        for number in range(core_times.LEAST_RUNS):
            database.add_core_times(
                gate, "2026-12-31T10:00:00Z", f"run-{number}", bench_record.host_name(), kind, speeds
            )
        slow = run(210.0)
        expect(f"the record of a slow run has the note: {slow}", len(slow) == 1 and "the memory was slow" in slow[0])
        expect("the record of a usual run has none", run(120.0) == ())
        expect("a run with no work directory of the gate is not judged", run(210.0, gate_work=None) == ())
        free = replace(where, share=None)
        expect("a run on no reserved core is not judged", run(210.0, place=free) == ())
        near = replace(where, near=bench_nodes.NearMemory(0, "/usr/bin/numactl"))
        notes = run(210.0, place=near)
        expect(f"a run with a different memory policy has no reference: {notes}", "0 of the 5" in notes[0])
        expect("a run that lost time to the host has its note too", len(run(210.0, steal_ticks=3)) == 1)
        found = database.last_core_times(gate, bench_record.host_name(), core, kind, 100)
        expect(
            f"the two judged runs wrote their speeds, and the one that lost time wrote none: {len(found)}",
            len(found) == core_times.LEAST_RUNS + 2,
        )
        (gate / database.FILE_NAME).write_bytes(b"no database, but a file with some text in it")
        expect("a damaged database stops no run, and its record has no note", run(210.0) == ())


def main(argv: list[str]) -> int:
    """Run each group of cases, and return 0 when each case holds."""
    groups = (
        times_cases,
        slow_cases,
        drift_cases,
        count_cases,
        store_cases,
        slower_host_cases,
        home_cases,
        run_cases,
    )
    return testing.run(__name__.removeprefix("assay."), argv, groups, is_lock_test=True)

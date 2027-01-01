"""core_times — the speed of each reserved core from run to run, and the note of a run that was slow as a whole.

Gap
    The harness reads a control beside the windows of a bench, and it compares each reading with the best one of its
    process (the control of bench/bench_harness.h).  So a process that is slow from its first window to its last one
    shows no slow window.  Such runs exist: on a shared host, about one run of `loop bench` in 65 read its memory 1.7
    times slower than the runs before and after it, in each of its reports.

Values
    A run gives one speed for each core that a report names as the only CPU of its measuring thread (times_of()):
      clock_ghz   the clock of the core, by the best report
      add_ps      the time of one of the adds that do not wait for each other, in ps, by the best report.  A lower clock
                  makes it longer, and so does other work on the core
      memory_ns   the time of one read of the memory in ns, by the median report

Reference
    The reference of a core is the median of its last REFERENCE_RUNS speeds.  The best time is no reference.  The least
    memory time of a core is a lucky reading, at half of its usual time, and with it almost each run would be slow.  The
    time of an add has no such reading: all runs of a quiet host stand within one step of the clock.

    Only some runs count for it:
      - The run has the settings of now: those of the kernel (kernel_settings() of assay.loop.machine) and the memory
        policy of the run (assay.loop.bench_nodes).  A change of a setting, of the kernel, of the processor or of the
        policy thus starts again with no reference.
      - The claim holds one core.  The other threads of a bench change the time of a memory read.
      - The run is usable, and no different claim shares its L3 groups.
    With fewer than LEAST_RUNS such speeds there is no reference, and a note says so.

    The reference can get worse, because only the last runs count.  After a long slow time, the slow speed is the
    reference, and no run is slow beside it.  So a note tells when the later half of the last HISTORY_RUNS speeds is
    slower than the earlier half (drift_notes()).  With a short history the halves are short too, so no slow time is long
    enough to become the reference with no note.

Judgment
    A run is slow as a whole when its add takes more than ADD_FACTOR times the reference, or its memory read more than
    MEMORY_FACTOR times.  Both are the bounds of the harness inside of a process.  The result is a note of the run and
    drops no report.  Slow memory changes only a row that misses the cache, and only the reader knows which row does.

Store
    The speeds stand in the table core_times of the database of the gate (assay.loop.database).  They tell of one
    machine, so they stay on their host and go into no file of test/metrics.  $XDG_CACHE_HOME moves that database, and
    $CRUCIBLE_CACHE_DIR does not.

`guard selftest tests.loop.test_core_times` does the test of the module.
"""

import statistics
from collections.abc import Sequence
from dataclasses import dataclass
from pathlib import Path

from assay.loop import bench_record, database
from assay.loop.database import CoreTime
from assay.readers import bench as bench_reader

# The speeds that give a reference, the fewest that do, and the speeds that tell of a slower reference (the reference).
REFERENCE_RUNS = 20
LEAST_RUNS = 5
HISTORY_RUNS = 2 * REFERENCE_RUNS
# How many times the reference an add and a memory read can take, 1 + 1 / kControlShareDivisor and kControlMemoryFactor
# of bench/bench_harness.h (the judgment).
ADD_FACTOR = 1.05
MEMORY_FACTOR = 1.4
PS_PER_NS = 1000.0


@dataclass(frozen=True, slots=True)
class Place:
    """Where and when a run measured: the work directory of the gate, the host, the settings of the host and of the run,
    the run and its time.

    `counts` tells if the speeds of the run count for the reference of a later run (the reference).
    """

    work: Path
    host: str
    settings: str
    run: str
    time: str
    counts: bool


def times_of(reports: Sequence[bench_reader.Report]) -> dict[int, CoreTime]:
    """Return the speed of each core of a run from its reports with a control (the values).

    A report whose thread could use more than one CPU gives none.  Complexity: linear in the reports.
    """
    by_cpu: dict[int, list[bench_reader.Report]] = {}
    for report in reports:
        has_control = report.control_readings > 0 and min(report.core_ghz, report.adds_per_cycle, report.memory_ns) > 0
        if has_control and report.cpu_count == 1 and report.cpu >= 0:
            by_cpu.setdefault(int(report.cpu), []).append(report)
    return {
        cpu: CoreTime(
            clock_ghz=max(report.core_ghz for report in found),
            add_ps=min(PS_PER_NS / (report.core_ghz * report.adds_per_cycle) for report in found),
            memory_ns=statistics.median(report.memory_ns for report in found),
        )
        for cpu, found in sorted(by_cpu.items())
    }


def reference_of(earlier: Sequence[CoreTime]) -> CoreTime | None:
    """Return the median of some speeds, or None for fewer than LEAST_RUNS (the reference).

    An even count gives the lower one of its two middle values.  Their mean would lie between a usual and a slow speed
    when half of the runs are slow, and then neither a slow run nor a slower host would have a note.
    """
    if len(earlier) < LEAST_RUNS:
        return None
    return CoreTime(*(statistics.median_low(values) for values in zip(*earlier, strict=True)))


def slow_notes(cpu: int, now: CoreTime, earlier: Sequence[CoreTime]) -> list[str]:
    """Return a note for each part of a run that was slow beside the last runs of its core (the judgment).

    Args:
        cpu: The CPU of the core
        now: The speed of the run
        earlier: The last speeds of the core that count, at most REFERENCE_RUNS
    """
    reference = reference_of(earlier)
    if reference is None:
        known = f"cpu{cpu} has {len(earlier)} of the {LEAST_RUNS} earlier runs that its reference needs"
        return [f"{known}, so a run that is slow as a whole does not show"]
    notes: list[str] = []
    usual = f"the median of the last {len(earlier)} runs of cpu{cpu}"
    if now.add_ps > ADD_FACTOR * reference.add_ps:
        notes.append(
            f"the core was slow for the whole run: an add took {now.add_ps:.1f} ps at {now.clock_ghz:.2f} GHz, and "
            f"{usual} is {reference.add_ps:.1f} ps at {reference.clock_ghz:.2f} GHz, so each row can be slow"
        )
    if now.memory_ns > MEMORY_FACTOR * reference.memory_ns:
        notes.append(
            f"the memory was slow for the whole run: a read took {now.memory_ns:.0f} ns, and {usual} is "
            f"{reference.memory_ns:.0f} ns, so a row that misses the cache can be slow"
        )
    return notes


def drift_notes(cpu: int, earlier: Sequence[CoreTime]) -> list[str]:
    """Return a note for each part of the speed of a core that is slower in its later runs (the reference).

    Args:
        cpu: The CPU of the core
        earlier: The last speeds of the core that count, the newest one first, at most HISTORY_RUNS
    """
    middle = len(earlier) // 2
    last, before = earlier[:middle], earlier[middle:]
    now, past = reference_of(last), reference_of(before)
    if now is None or past is None:
        return []
    return [
        f"the host is slower than before for cpu{cpu}: {name} takes {value:.0f} {unit} in its last {len(last)} runs, and "
        f"{older:.0f} {unit} in the {len(before)} runs before, so the reference is slower too"
        for name, unit, value, older, factor in (
            ("an add", "ps", now.add_ps, past.add_ps, ADD_FACTOR),
            ("a memory read", "ns", now.memory_ns, past.memory_ns, MEMORY_FACTOR),
        )
        if value > factor * older
    ]


def judged(reports: Sequence[bench_reader.Report], place: Place) -> tuple[str, ...]:
    """Return the notes of a run beside the earlier runs of its cores, and write its speeds when they count (the store).

    A run with no control gives no note and no row.  The run itself is not in its own reference.

    Raises:
        database.DatabaseError: If the database cannot be read or written
    """
    times = times_of(reports)
    notes: list[str] = []
    for cpu, now in times.items():
        found = database.last_core_times(place.work, place.host, cpu, place.settings, HISTORY_RUNS)
        notes += [*slow_notes(cpu, now, found[:REFERENCE_RUNS]), *drift_notes(cpu, found)]
    if times and place.counts:
        database.add_core_times(place.work, place.time, place.run, place.host, place.settings, times)
    return tuple(notes)


def does_count(reasons: Sequence[str], cores: Sequence[int], share: str) -> bool:
    """Tell if the speeds of a run count for a reference: a usable run on one core with its L3 groups (the reference)."""
    return not reasons and len(cores) == 1 and share != bench_record.SHARE_SHARED

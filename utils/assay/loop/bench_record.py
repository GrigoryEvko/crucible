"""bench_record — the judgment of one run of a bench, the record of each run of `loop bench`, and the rounds.

The judgment
    judgment_of() gives each reason why a run of a bench does not count, in
    this sequence: an exit other than 0, a tail that does not read, a run
    with no pin, a busy host, and steal time on a core of the run that no
    report can judge.  It also gives each report that it drops: a report
    whose cores lost a tick of steal in its sampled loop, and a report with
    a pause over the bound of the harness (the pause check of
    bench/bench_harness.h).  A run with no reason and no drop is valid.  A
    run with no reason is usable: each report that it does not drop is a
    clean copy.  `loop bench` and the evidence runner
    (assay.loop.evidence.measurement) judge a run with this one function.
    The host is busy above QUIET_OTHERS_PCT of assay.loop.history.  The
    fence of a run is an input: on the cores of a partition or of the
    isolated CPUs, a busy host is a note and not a reason, because the fence
    keeps the other processes off those cores.  The gate runs for most of
    each day, and a busy host would make each run on this host not valid.
    Steal time and a pause reach a fenced core, so they stay reasons or
    drops.  The evidence runner judges with no fence, so a busy host stays a
    reason there.

    The harness reads the steal of the cores of the claim at the start and
    at the end of the sampled loop of each report.  When a report gives
    such a reading, the steal of the whole run is a note, because steal
    outside each sampled loop changes no sample, and the report whose loop
    saw a tick is dropped.  A report of a program built before that reading
    gives none, and the steal of the whole run then stays a reason.  A tick
    of the steal column is TICK_MS, so a steal of less than one tick in a
    sampled loop is not seen.  A report whose other threads park is judged
    by those ticks alone, and a note says so.

    The harness also judges each window of a report whose measuring thread
    made no sleep and whose other threads each spun (the judgment of each
    window of bench/bench_harness.h).  Such a report counts its clean
    windows, and it gives the percentiles of the samples of its clean
    windows.  The judgment drops it only when it has fewer clean windows than
    it needs, CLEAN_WINDOWS or each window of a loop of fewer windows
    (windows_needed()), and then for the kind DROP_WINDOWS.  The
    steal ticks and the pause of its whole loop judge it no more, because the
    windows place each loss.  A note names each such report whose loop saw a
    tick of steal.  The record of the rounds takes the percentiles of the
    clean windows of such a report as its p50, its p99 and its max.

The rounds
    A report of record needs ROUNDS clean copies.  run_rounds() runs a bench
    again on its claim until each report has them, or until ROUNDS *
    ROUND_FACTOR rounds.  It stops at the first round with an exit other
    than 0, with no pin, or with no report, because a round more does not
    change that.  It also stops when a report cannot reach its copies in
    the rounds that are left (hopeless_reports()).  rounds_record() gives
    the record of the rounds: for each
    report its copies, the rounds that it needed, its drops by kind, the
    median of its p50 with the first and the third quartile, the median of
    its p99, its largest max, and the notes.  rounds_lines() refuses the
    rounds when a report has fewer clean copies than it needs, and it names
    each such report.  It refuses the rounds of a bench that gave no report
    too, because no number of such a run is of record: nothing judged its
    steal, its pauses or its spread.  Only a bench of PROFILE_WRITERS gives
    no report and no refusal.  The record of the rounds is RUN.json in
    ROUNDS_DIR, with the names of the records of its rounds.

The record
    Each run of `loop bench` writes one record, RUN.json in RUNS_DIR of the
    work root of the cache: the target, the tree, its HEAD, the sha256 of the
    program, the host, the cores, the steal time of each core in ms, the
    share of the other processes, the exit, the reports of the JSON tail
    (assay.readers.bench), the reasons, the notes and the kind of each drop
    of a report.  It also holds the share of the claim, its wall time, and each
    run and claim that used a core of its L3 groups at the same time
    (assay.loop.bench_groups).  The verdict of a run whose claim shared its
    groups says that no number of it is of record.  The name RUN is the UTC time,
    the target and a short random part, such as
    20261211T140203-bench_philox-3fa9.  A record older than RECORD_DAYS days
    goes at the next write, and so does each record past the newest
    RECORDS_KEPT.  assay.loop.bench_compare reads the records.

`guard selftest tests.loop.test_bench_record` does a test of the module.
"""

import hashlib
import json
import os
import secrets
import statistics
import time
from collections import Counter
from collections.abc import Callable, Mapping, Sequence
from dataclasses import asdict, dataclass, field
from pathlib import Path

from assay.core import cache
from assay.loop import history as loop_history
from assay.readers import bench as bench_reader

# The directory of the records in the work root of the cache, the age of the oldest record that stays in days, and the
# most records that stay (the record).
RUNS_DIR = Path("bench") / "runs"
RECORD_DAYS = 30
RECORDS_KEPT = 2000
DAY_S = 24 * 3600.0
# The bytes of the random part of the name of a run, and the block of a read of a program for its hash (the record).
RANDOM_BYTES = 2
HASH_BLOCK = 1 << 20
# The tick of the steal column of /proc/stat in ms, the USER_HZ of 100 (the judgment).
TICK_MS = 10
# The bound of the pause check of the harness in ms, kPauseBoundNs of bench/bench_harness.h (the judgment).
PAUSE_BOUND_MS = 1
# The share of steal in percent by which the claim of assay.loop.bench still admits a core (SHARE_OUT_PCT there).  The
# harness bounds the loss of a spinning thread by the same share of its window (kSpinLostShareDivisor of
# bench/bench_harness.h), and the self-test of assay.loop.bench refuses two shares that differ (the judgment).
CLAIM_SHARE_PCT = 0.1
# The clean windows that a report that the windows judged needs, kCleanWindowsNeeded of bench/bench_harness.h, and the
# most time in us that a judged thread loses in a clean window, kWindowLostBoundNs there.  The self-test of
# assay.loop.bench refuses a count that differs (the judgment).
CLEAN_WINDOWS = 32
WINDOW_BOUND_US = 100
# The sources of the steal of a run: the steal clock of the host in ns, read through the tool of the bench preset
# (assay.loop.bench), and the steal ticks of /proc/stat.  The ticks add the steal of an idle span of a core to its
# first tick of the next run, and the clock does not.  A run that no window judged is stolen by the clock when one core
# lost more than CLOCK_BOUND_MS, the bound of one clean window, so a quiet run passes and the bound does not grow with
# the length of the run (the judgment).
SOURCE_CLOCK = "clock"
SOURCE_TICKS = "ticks"
CLOCK_BOUND_MS = WINDOW_BOUND_US / 1000.0
# The note of a run that only the ticks judged, so no table of it can call the host quiet.
TICKS_NOTE = f"the steal clock did not read, so steal of less than {TICK_MS} ms on a core does not show"
# The kinds of the drop of a report from a round: its cores lost a tick of steal in its sampled loop, a thread lost
# more than the bound of the pause check, a report that the windows judged has too few clean windows, the round has a
# reason so no report of it counts, or the round has no such report (the rounds).
DROP_STEAL = "steal"
DROP_PAUSE = "pause"
DROP_WINDOWS = "windows"
DROP_ROUND = "round"
DROP_ABSENT = "absent"
# The clean copies that a report of record needs by default, the most rounds for each copy that it needs, and the
# directory of the records of the rounds (the rounds).
ROUNDS = 5
ROUND_FACTOR = 3
ROUNDS_DIR = Path("bench") / "rounds"
# The benches whose result is the host profile, which they write themselves, and not a row of a report (the rounds).
PROFILE_WRITERS = frozenset({"bench_host_calibrate"})
# The share of a run whose claim let other claims use its L3 groups (Share of assay.loop.bench_groups), and the words of
# its verdict.
SHARE_SHARED = "shared"
SHARED_VERDICT = "the claim shared its L3 groups (--shared), so no number of this run is of record"
VOICE = "loop bench"


class RecordError(Exception):
    """A record of a run cannot be read or written."""


@dataclass(frozen=True, slots=True)
class RunRecord:
    """The record of one run of a bench (the record).

    `stolen_ms` maps the name of each core of the run, such as cpu224, to its steal time in ms.  `others_pct` is the
    share of the other processes of the host, or None when the host gave none.  `reports` holds the fields of each
    report of the JSON tail.  `reasons` holds each reason of judgment_of(), and a usable run has none.  `notes` holds
    each note of judgment_of(), such as a busy host outside the fenced cores of the run.  `drops` maps the name of each
    report that judgment_of() drops to the kind of the drop, DROP_STEAL or DROP_PAUSE.  `order` holds the cores of the
    run in the order of the claim, slot 0 first, or nothing for a run of no claim.  `words` holds the program and its
    arguments, so a record of the target "command" names its command.  `marks` maps the name of each marked row of a
    scale run to its loss (assay.loop.bench_scale), and it is empty for each other run.

    `share` tells who could use the other cores of the L3 groups of the run: a value of Share of
    assay.loop.bench_groups, or "" for a run of no claim and of an older tree.  `beside` holds a text for each run and
    each claim that used a core of these groups while the run ran, and `wall_s` is the time of the run in seconds.
    `spread` tells which slots stood in which L3 group, one text for each group, and it is empty for a run in one group.
    `steal_source` tells what gave `stolen_ms`: SOURCE_CLOCK, SOURCE_TICKS, or "" for a run with no core of a claim and
    of an older tree.  `memory` names the memory policy of the run, POLICY or NO_POLICY of assay.loop.bench_nodes, or ""
    for a run of an older tree.
    """

    run: str
    target: str
    tree: str
    head: str
    program_sha256: str
    host: str
    cores: tuple[int, ...]
    stolen_ms: dict[str, float]
    others_pct: float | None
    exit: int | None
    reports: tuple[dict[str, float | str], ...]
    reasons: tuple[str, ...]
    time: str = ""
    notes: tuple[str, ...] = ()
    drops: dict[str, str] = field(default_factory=dict)
    order: tuple[int, ...] = ()
    words: tuple[str, ...] = ()
    marks: dict[str, str] = field(default_factory=dict)
    share: str = ""
    beside: tuple[str, ...] = ()
    wall_s: float = 0.0
    spread: tuple[str, ...] = ()
    steal_source: str = ""
    memory: str = ""

    @property
    def is_shared(self) -> bool:
        """True when the claim of the run let other claims use its L3 groups, so no number of it is of record."""
        return self.share == SHARE_SHARED

    @property
    def is_usable(self) -> bool:
        """True when the run has no reason of judgment_of(), so each report that it does not drop is a clean copy."""
        return not self.reasons

    @property
    def is_valid(self) -> bool:
        """True when the run has no reason of judgment_of(), drops no report and marks no row."""
        return not self.reasons and not self.drops and not self.marks

    def report_map(self) -> dict[str, dict[str, float | str]]:
        """Return the reports of the run by their names."""
        return {str(report["name"]): report for report in self.reports}

    def clean_report(self, name: str) -> dict[str, float | str] | None:
        """Return the report of a name when it is a clean copy: the run is usable and does not drop it, or None."""
        if not self.is_usable or name in self.drops:
            return None
        return self.report_map().get(name)

    def drop_of(self, name: str) -> str | None:
        """Return the kind of the drop of the report of a name from this run, or None for a clean copy (the rounds)."""
        if not self.is_usable:
            return DROP_ROUND
        if name not in self.report_map():
            return DROP_ABSENT
        return self.drops.get(name)

    def drop_lines(self) -> list[str]:
        """Return one line for each report that the run drops, with the facts of the report (the judgment)."""
        found = self.report_map()
        return [drop_line(name, kind, found.get(name, {})) for name, kind in sorted(self.drops.items())]

    def verdict(self) -> str:
        """Return the words that the command prints beside the name of the record (the record).

        A usable run with no report has no valid number: nothing judged its times.  So its verdict says that and never
        "valid", unless its bench writes the host profile.
        """
        if not self.is_usable:
            return f"NOT VALID: {'; '.join(self.reasons)}"
        if self.is_shared:
            return SHARED_VERDICT
        if self.drops:
            return f"usable, with the reports {', '.join(sorted(self.drops))} dropped"
        if self.marks:
            return f"usable, with a mark on {len(self.marks)} of {len(self.reports)} rows"
        if not self.reports and self.target not in PROFILE_WRITERS:
            return "no report of the harness, so no number of this run is of record"
        return "valid"


# ── The judgment ───────────────────────────────────────────────────────────


def steal_text(stolen: Mapping[int, float], source: str = SOURCE_TICKS) -> str:
    """Return the steal time of each core over the bound of its source, such as "cpu224 40 ms, cpu226 10 ms", or "".

    The steal clock gives three decimals and the bound of one clean window (CLOCK_BOUND_MS), and the ticks give whole
    milliseconds and no bound (the judgment).
    """
    bound = steal_bound_ms(source)
    digits = 3 if source == SOURCE_CLOCK else 0
    return ", ".join(
        f"cpu{core} {stolen_ms:.{digits}f} ms" for core, stolen_ms in sorted(stolen.items()) if stolen_ms > bound
    )


def steal_bound_ms(source: str) -> float:
    """Return the most steal in ms that one core of a run that no window judged can lose: the bound of one clean window
    by the steal clock, and no steal by the ticks (the judgment)."""
    return CLOCK_BOUND_MS if source == SOURCE_CLOCK else 0.0


def number_of(report: Mapping[str, float | str], key: str) -> float:
    """Return a number field of the fields of a report, or 0.0 when the report does not give it."""
    value = report.get(key, 0.0)
    return float(value) if isinstance(value, int | float) else 0.0


def windows_needed(report: Mapping[str, float | str]) -> float:
    """Return the clean windows that a report that the windows judged needs: the count that the harness gave, or
    CLEAN_WINDOWS and at most each window of the loop for a report that gave none (the judgment)."""
    given = number_of(report, "clean_windows_needed")
    return given if given > 0 else min(float(CLEAN_WINDOWS), number_of(report, "window_count"))


def loss_text(kind: str, report: Mapping[str, float | str]) -> str:
    """Return the facts of the loss of one report for a kind of drop, from its fields (the judgment)."""
    if kind == DROP_STEAL and report.get("steal_source") == SOURCE_CLOCK:
        unknown = number_of(report, "clock_unknown_cores")
        known = (
            f"one core lost {number_of(report, 'clock_steal_max_ns') / 1000:.0f} us of steal in its sampled loop by "
            f"the steal clock, against a bound of {WINDOW_BOUND_US} us"
        )
        return known if unknown == 0 else f"the steal of {unknown:.0f} cores of its claim is not known, and {known}"
    if kind == DROP_STEAL:
        return (
            f"its cores lost {number_of(report, 'steal_ticks'):.0f} ticks of steal of "
            f"{TICK_MS} ms in its sampled loop, on {number_of(report, 'stolen_cores'):.0f} of "
            f"{number_of(report, 'steal_cores'):.0f} cores"
        )
    if kind == DROP_PAUSE:
        return (
            f"the measuring thread lost {number_of(report, 'pause_ns') / 1e6:.2f} ms "
            f"to a pause, against a bound of {PAUSE_BOUND_MS} ms, and "
            f"{number_of(report, 'spin_paused_threads'):.0f} spinning threads passed the bound of their window, "
            f"with a largest loss of {number_of(report, 'spin_lost_ns') / 1e6:.2f} ms"
        )
    if kind == DROP_WINDOWS:
        return (
            f"{number_of(report, 'clean_windows'):.0f} of "
            f"{number_of(report, 'window_count'):.0f} windows of {number_of(report, 'window_ns') / 1e6:.2f} ms were "
            f"clean, fewer than {windows_needed(report):.0f}: a judged thread lost more than {WINDOW_BOUND_US} us in "
            "each other window"
        )
    return kind


def drop_line(name: str, kind: str, report: Mapping[str, float | str]) -> str:
    """Return the line of the drop of one report, with the facts of its fields (the judgment)."""
    return f"the report {name} is dropped: {loss_text(kind, report)}"


def report_drop(report: bench_reader.Report) -> str | None:
    """Return the kind of the drop of one report, or None for a clean report (the judgment).

    A report that the windows judged drops only for too few clean windows, DROP_WINDOWS.  Each other report drops for
    DROP_STEAL before DROP_PAUSE.
    """
    if report.is_window_judged:
        return DROP_WINDOWS if report.clean_windows < windows_needed(report_fields(report)) else None
    if report.is_stolen:
        return DROP_STEAL
    if report.is_paused:
        return DROP_PAUSE
    return None


@dataclass(frozen=True, slots=True)
class Judgment:
    """The judgment of one run: each reason why it does not count, each note, and each report that it drops or marks.

    `drops` maps the name of each dropped report to the kind of its drop, DROP_STEAL or DROP_PAUSE.  `marks` maps the
    name of each marked row of a scale run to its loss (scale_judgment() of assay.loop.bench_scale).
    """

    reasons: tuple[str, ...]
    notes: tuple[str, ...] = ()
    drops: dict[str, str] = field(default_factory=dict)
    marks: dict[str, str] = field(default_factory=dict)

    def skip_reasons(self, reports: Sequence[bench_reader.Report]) -> tuple[str, ...]:
        """Return each reason of the run, then the line of each drop, for a caller that counts a whole run."""
        fields = {report.name: report_fields(report) for report in reports}
        return (*self.reasons, *(drop_line(name, kind, fields.get(name, {})) for name, kind in self.drops.items()))


def judgment_of(
    status: int | None,
    found: Sequence[bench_reader.Report] | str | None,
    stolen: Mapping[int, float] | None,
    others_pct: float | None,
    is_pinned: bool = True,
    is_fenced: bool = False,
    steal_source: str = SOURCE_TICKS,
) -> Judgment:
    """Return the judgment of one run of a bench: each reason in the sequence of the judgment, each note and each drop.

    On fenced cores, a busy host, or a host that gives no busy time, is a note: the fence keeps the other processes
    off the cores of the run.  Steal time and a pause reach a fenced core, so they stay reasons or drops.  When a
    report reads the steal of its own cores, the steal of the whole run is a note, and each report whose sampled loop
    saw steal is a drop (the judgment).  The steal of the whole run counts a core over the bound of its source
    (steal_bound_ms): by the steal clock, more than the bound of one clean window, and by the ticks, a tick.

    Args:
        status: The exit of the program, or None for a run past its time limit
        found: The reports of the JSON tail, None for a program with no tail, or the error of a tail that does not read
        stolen: The steal time of each core in ms, or None when the statistics give none
        others_pct: The share of the other processes of the host in percent, or None when the host gives none
        is_pinned: False for a run with no pin
        is_fenced: True for a run on the cores of a fence of the host: a partition or the isolated CPUs
        steal_source: The source of `stolen`, SOURCE_CLOCK or SOURCE_TICKS
    """
    reasons: list[str] = []
    notes: list[str] = []
    reports = () if found is None or isinstance(found, str) else found
    if status is None:
        reasons.append("the bench ran for more time than its limit")
    elif status != 0:
        reasons.append(f"the bench stopped with the status {status}")
    if isinstance(found, str):
        reasons.append(found)
    if not is_pinned:
        reasons.append("the bench ran with no pin, on cores that other work shares")
    quiet_pct = loop_history.QUIET_OTHERS_PCT
    host = ""
    if others_pct is None:
        host = "the host gave no busy time"
    elif others_pct > quiet_pct:
        host = f"other processes used {others_pct:.1f} % of the host, more than {quiet_pct:g} %"
    if host and is_fenced:
        notes.append(f"{host}, outside the fenced cores of the run")
    elif host:
        reasons.append(host)
    drops = {report.name: kind for report in reports if (kind := report_drop(report)) is not None}
    lost = steal_text(stolen or {}, steal_source)
    if lost:
        bound = steal_bound_ms(steal_source)
        total = sum(stolen_ms for stolen_ms in (stolen or {}).values() if stolen_ms > bound)
        digits = 3 if steal_source == SOURCE_CLOCK else 0
        by_clock = " by the steal clock" if steal_source == SOURCE_CLOCK else ""
        steal = f"the cores lost {total:.{digits}f} ms to steal{by_clock} ({lost})"
        if not any(report.steal_cores > 0 for report in reports):
            reasons.append(f"{steal}: the hypervisor ran other work on their host cores")
        elif not any(report.is_stolen for report in reports):
            notes.append(f"{steal} outside the sampled loops of the reports, so no sample holds it")
    notes += [
        f"the report {report.name} has {report.parked_threads:.0f} threads that park, so only the steal "
        + ("clock of its whole loop judges" if report.steal_source == SOURCE_CLOCK else f"ticks of {TICK_MS} ms judge")
        + " their cores"
        for report in reports
        if report.parked_threads > 0 and not report.is_window_judged
    ]
    notes += [
        f"the report {report.name} saw {seen_steal_text(report)} or a pause in its sampled loop, and its windows "
        f"placed each loss: {report.clean_windows:.0f} of {report.window_count:.0f} windows were clean"
        for report in reports
        if report.is_window_judged and (report.is_stolen or report.is_paused) and report.name not in drops
    ]
    notes += [
        f"the processor mispredicted {report.indirect_misses / report.indirect_branches * 100:.1f} % of the indirect "
        f"branches of the report {report.name}, so its time holds the branch predictor"
        for report in reports
        if report.mispredicted_calls > 0 and report.indirect_branches > 0
    ]
    notes += [slow_host_text(report) for report in reports if report.slow_windows > 0]
    notes += [slow_memory_text(report) for report in reports if report.slow_memory_windows > 0]
    return Judgment(tuple(reasons), tuple(notes), drops)


def slow_host_text(report: bench_reader.Report) -> str:
    """Return the note of a report whose control was slow beside some of its windows: the windows, their samples, and
    how much slower the clock and the share of the core were (the judgment)."""
    return (
        f"the control beside the report {report.name} was slow at {report.slow_windows:.0f} of "
        f"{report.window_count:.0f} windows, which hold {report.slow_samples:.0f} of its {report.n:.0f} samples: the "
        f"clock of the core took up to {report.slowest_chain:.2f} times as long and its share of the core up to "
        f"{report.slowest_wide:.2f} times, so a slow time there comes from the host"
    )


def slow_memory_text(report: bench_reader.Report) -> str:
    """Return the note of a report whose memory reads were slow beside some of its windows: the windows, their samples,
    and how much slower a read was (the judgment).  The other threads of the bench can be the cause too."""
    return (
        f"the memory beside the report {report.name} was slow at {report.slow_memory_windows:.0f} of "
        f"{report.window_count:.0f} windows, which hold {report.slow_memory_samples:.0f} of its {report.n:.0f} "
        f"samples: a read took up to {report.slowest_memory:.1f} times as long, so other work on the L3 cache or the "
        "memory, of the host or of the bench itself, is in their time"
    )


def seen_steal_text(report: bench_reader.Report) -> str:
    """Return the steal of the sampled loop of a report by its source, such as "120 us of steal on one core by the
    steal clock" or "2 ticks of steal" (the judgment)."""
    if report.steal_source == SOURCE_CLOCK:
        return f"{report.clock_steal_max_ns / 1000:.0f} us of steal on one core by the steal clock"
    return f"{report.steal_ticks:.0f} ticks of steal"


# ── The record ─────────────────────────────────────────────────────────────


def runs_dir() -> Path:
    """Return the directory of the records of the runs in the work root of the cache."""
    return cache.work_root() / RUNS_DIR


def run_name(target: str, moment: float) -> str:
    """Return the name of a new run: the UTC time, the target and a short random part."""
    stamp = time.strftime("%Y%m%dT%H%M%S", time.gmtime(moment))
    return f"{stamp}-{target}-{secrets.token_hex(RANDOM_BYTES)}"


def program_hash(path: Path) -> str:
    """Return the sha256 of a program, or "" when it cannot be read.  Complexity: linear in its bytes."""
    digest = hashlib.sha256()
    try:
        with open(path, "rb") as handle:
            for block in iter(lambda: handle.read(HASH_BLOCK), b""):
                digest.update(block)
    except OSError:
        return ""
    return digest.hexdigest()


def report_fields(report: bench_reader.Report) -> dict[str, float | str]:
    """Return the fields of one report for a record."""
    return {key: value for key, value in asdict(report).items() if isinstance(value, float | int | str)}


def stolen_names(stolen: Mapping[int, float]) -> dict[str, float]:
    """Return the steal time of each core by the name of the core, such as cpu224, for a record."""
    return {f"cpu{core}": round(stolen_ms, 3) for core, stolen_ms in sorted(stolen.items())}


def written(record: RunRecord, directory: Path | None = None, now: float | None = None) -> Path:
    """Write a record into the directory of the records, prune the old records, and return its path.

    Raises:
        RecordError: If the record cannot be written
    """
    folder = directory if directory is not None else runs_dir()
    path = folder / f"{record.run}.json"
    try:
        folder.mkdir(parents=True, exist_ok=True)
        cache.write_atomic(path, json.dumps(asdict(record), indent=1, sort_keys=True).encode("utf-8"))
    except OSError as problem:
        raise RecordError(f"the record {path} cannot be written: {problem}") from None
    pruned(folder, time.time() if now is None else now)
    return path


def pruned(folder: Path, now: float) -> list[Path]:
    """Remove each record older than RECORD_DAYS and each record past the newest RECORDS_KEPT, and return them.

    Complexity: one stat of each record, and a sort of them.
    """
    found: list[tuple[float, Path]] = []
    for path in folder.glob("*.json"):
        try:
            found.append((path.stat().st_mtime, path))
        except OSError:
            continue
    found.sort(reverse=True)
    oldest = now - RECORD_DAYS * DAY_S
    removed = [path for index, (mtime, path) in enumerate(found) if index >= RECORDS_KEPT or mtime < oldest]
    for path in removed:
        path.unlink(missing_ok=True)
    return removed


def read_record(name: str, directory: Path | None = None) -> RunRecord:
    """Return the record of a run, from its name, its file name or its path.

    Raises:
        RecordError: If no such record exists, or it does not read
    """
    folder = directory if directory is not None else runs_dir()
    path = Path(name)
    if not path.is_file():
        path = folder / (name if name.endswith(".json") else f"{name}.json")
    try:
        value = json.loads(path.read_text(encoding="utf-8"))
        value["cores"] = tuple(value["cores"])
        value["reports"] = tuple(value["reports"])
        value["reasons"] = tuple(value["reasons"])
        value["notes"] = tuple(value.get("notes", ()))
        value["drops"] = dict(value.get("drops", {}))
        value["order"] = tuple(value.get("order", ()))
        value["words"] = tuple(value.get("words", ()))
        value["marks"] = dict(value.get("marks", {}))
        value["beside"] = tuple(value.get("beside", ()))
        value["spread"] = tuple(value.get("spread", ()))
        return RunRecord(**value)
    except (OSError, ValueError, TypeError, KeyError) as problem:
        raise RecordError(f"the record of the run {name} does not read from {path}: {problem}") from None


def host_name() -> str:
    """Return the name of the host."""
    return os.uname().nodename


# ── The rounds ─────────────────────────────────────────────────────────────


@dataclass(frozen=True, slots=True)
class RowRecord:
    """The record of one report over the rounds of a bench (the rounds).

    `copies` counts its clean copies, and `rounds` the rounds that it needed for the copies of record, or None when it
    has fewer.  `drops` counts its drops by kind.  `p50` is the median of the p50 of its copies, with the first and
    the third quartile, `p99` the median of their p99, and `max` the largest max.  The numbers are 0.0 for a report
    with no copy.
    """

    name: str
    copies: int
    rounds: int | None
    drops: dict[str, int]
    p50: float
    p50_q1: float
    p50_q3: float
    p99: float
    max: float


@dataclass(frozen=True, slots=True)
class RoundsRecord:
    """The record of the rounds of one bench on one claim: the copies that each report needs, the most rounds, the
    names of the records of the rounds, the record of each report, and the notes (the rounds).

    `cores` holds the cores of the first round.  `orders` holds the cores of each round in the order of the claim,
    slot 0 first, in the order of `runs`: a claim can move slot 0 between two rounds (reranked() of assay.loop.bench).
    """

    run: str
    target: str
    host: str
    cores: tuple[int, ...]
    needed: int
    limit: int
    runs: tuple[str, ...]
    rows: tuple[RowRecord, ...]
    notes: tuple[str, ...]
    time: str = ""
    orders: tuple[tuple[int, ...], ...] = ()
    # True when a claim of the rounds let other claims use its L3 groups, so no number of them is of record.
    is_shared: bool = False

    @property
    def short(self) -> tuple[RowRecord, ...]:
        """Return the record of each report with fewer clean copies than it needs."""
        return tuple(row for row in self.rows if row.rounds is None)

    @property
    def is_valid(self) -> bool:
        """True when the rounds gave a report, and each report has the clean copies that it needs."""
        return bool(self.rows) and not self.short


def report_names(records: Sequence[RunRecord]) -> list[str]:
    """Return the name of each report of the usable rounds, in the order of their first round.

    Complexity: linear in the reports of the rounds.
    """
    names: dict[str, None] = {}
    for record in records:
        if record.is_usable:
            names.update(dict.fromkeys(record.report_map()))
    return list(names)


def rounds_needed(records: Sequence[RunRecord], name: str, needed: int) -> int | None:
    """Return the count of the rounds after which the report of a name has `needed` clean copies, or None."""
    copies = 0
    for count, record in enumerate(records, start=1):
        if record.clean_report(name) is not None:
            copies += 1
            if copies >= needed:
                return count
    return None


def is_complete(records: Sequence[RunRecord], needed: int) -> bool:
    """True when the rounds gave a report, and each report has `needed` clean copies.

    Complexity: O(n * r) in the reports and the rounds.
    """
    names = report_names(records)
    return bool(names) and all(rounds_needed(records, name, needed) is not None for name in names)


def is_final(record: RunRecord) -> bool:
    """True when a round more cannot change the round: an exit other than 0, no pin, or no report (the rounds)."""
    return record.exit != 0 or not record.cores or not record.reports


def quartiles(values: Sequence[float]) -> tuple[float, float, float]:
    """Return the first quartile, the median and the third quartile of the values, by the inclusive method.

    One value is its own quartiles, and no value gives zeros.  Complexity: O(n log n) for the sort.
    """
    if not values:
        return 0.0, 0.0, 0.0
    if len(values) == 1:
        return values[0], values[0], values[0]
    first, middle, third = statistics.quantiles(values, n=4, method="inclusive")
    return first, middle, third


def copy_number(report: Mapping[str, float | str], key: str) -> float:
    """Return the p50, the p99 or the max of a clean copy: of its clean windows when the windows judged the report,
    and else of all its samples (the judgment)."""
    return number_of(report, f"clean_{key}") if number_of(report, "window_judged") > 0 else number_of(report, key)


def row_of(records: Sequence[RunRecord], name: str, needed: int) -> RowRecord:
    """Return the record of the report of a name over the rounds (the rounds)."""
    copies = [report for record in records if (report := record.clean_report(name)) is not None]
    first, middle, third = quartiles([copy_number(report, "p50") for report in copies])
    p99 = statistics.median(copy_number(report, "p99") for report in copies) if copies else 0.0
    largest = max((copy_number(report, "max") for report in copies), default=0.0)
    drops = Counter(kind for record in records if (kind := record.drop_of(name)) is not None)
    return RowRecord(
        name,
        len(copies),
        rounds_needed(records, name, needed),
        dict(sorted(drops.items())),
        middle,
        first,
        third,
        p99,
        largest,
    )


def run_rounds(
    run_one: Callable[[], RunRecord], needed: int = ROUNDS, say: Callable[[str], None] = print
) -> tuple[RunRecord, ...]:
    """Run a bench in rounds until each report has `needed` clean copies, or for at most needed * ROUND_FACTOR rounds.

    `run_one` runs the bench one time on the claim of the caller, and it gives the record of the round.  The rounds
    stop at a round that is final (is_final()).  Each round that does not count and each drop is said with its reason.
    Complexity: at most needed * ROUND_FACTOR runs.
    """
    limit = needed * ROUND_FACTOR
    records: list[RunRecord] = []
    while len(records) < limit:
        record = run_one()
        records.append(record)
        if is_final(record):
            say(
                f"{VOICE}: the rounds stop at {record.run}: a round more does not change its exit, its pin or its reports"
            )
            break
        if not record.is_usable:
            say(f"{VOICE}: the round {record.run} does not count: {'; '.join(record.reasons)}")
        for line in record.drop_lines():
            say(f"{VOICE}: in the round {record.run}, {line}")
        if is_complete(records, needed):
            break
        left = limit - len(records)
        hopeless = hopeless_reports(records, needed, left)
        if hopeless:
            say(
                f"{VOICE}: the rounds stop at {record.run}: the reports {', '.join(hopeless)} cannot reach {needed} "
                f"clean copies, with {counted(left, 'round')} left"
            )
            break
    return tuple(records)


def hopeless_reports(records: Sequence[RunRecord], needed: int, left: int) -> list[str]:
    """Return each report that cannot reach `needed` clean copies in the `left` rounds that are left (the rounds).

    A report has its copies so far, and at most one more copy in each round that is left.  Complexity: O(n * r) in
    the reports and the rounds.
    """
    return [
        name
        for name in report_names(records)
        if sum(record.clean_report(name) is not None for record in records) + left < needed
    ]


def tick_note() -> str:
    """Return the note of the resolution of the judgment of a report, which each record of rounds states."""
    return (
        f"the steal column of /proc/stat counts in ticks of {TICK_MS} ms, so a sampled loop that lost less than one "
        f"tick to steal reads as clean.  The pause check judges the measuring thread at {PAUSE_BOUND_MS} ms, and each "
        f"spinning thread at the larger of {PAUSE_BOUND_MS} ms and {CLAIM_SHARE_PCT:g} % of its window.  A report "
        f"whose threads each spun is judged by each window, and it needs {CLEAN_WINDOWS} windows in which each thread "
        f"lost at most {WINDOW_BOUND_US} us"
    )


def rounds_record(records: Sequence[RunRecord], needed: int, target: str, moment: float) -> RoundsRecord:
    """Return the record of the rounds of one bench (the rounds).

    The notes are the note of the resolution, then each note of the rounds one time, in the order of their first round.
    """
    notes = dict.fromkeys((tick_note(), *(note for record in records for note in record.notes)))
    first = records[0] if records else None
    return RoundsRecord(
        run_name(target, moment),
        target,
        first.host if first else host_name(),
        first.cores if first else (),
        needed,
        needed * ROUND_FACTOR,
        tuple(record.run for record in records),
        tuple(row_of(records, name, needed) for name in report_names(records)),
        tuple(notes),
        time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime(moment)),
        tuple(record.order for record in records),
        any(record.is_shared for record in records),
    )


def counted(count: int, noun: str) -> str:
    """Return a count with its noun, such as "1 round" or "5 rounds"."""
    return f"{count} {noun}" if count == 1 else f"{count} {noun}s"


def drops_text(drops: Mapping[str, int]) -> str:
    """Return the drops of a report by kind, such as ", dropped: pause 1, steal 2", or ""."""
    return f", dropped: {', '.join(f'{kind} {count}' for kind, count in drops.items())}" if drops else ""


def rounds_lines(record: RoundsRecord) -> tuple[int, list[str]]:
    """Return the exit and the lines of the verdict of the rounds of one bench (the rounds).

    The verdict refuses the rounds when a report has fewer clean copies than it needs, and the refusal names each such
    report.  It refuses rounds with no report, such as the rounds of a bench with no JSON tail, unless the bench is one
    of PROFILE_WRITERS.
    """
    if not record.rows:
        if record.target in PROFILE_WRITERS:
            return 0, [f"{VOICE}: {record.target} writes the host profile, and it gives no report"]
        refusal = (
            f"{VOICE}: REFUSED, the rounds of {record.target} gave no report of the harness, so no number of this run "
            f"is of record.  Give each row of the bench as a bench::Report, and call bench::emit_reports at its end"
        )
        return 1, [refusal]
    short = record.short
    if short:
        named = ", ".join(
            f"{row.name} ({row.copies} of {record.needed} clean copies{drops_text(row.drops)})" for row in short
        )
        head = (
            f"{VOICE}: REFUSED, {len(short)} of {len(record.rows)} reports fell short after "
            f"{counted(len(record.runs), 'round')} of at most {record.limit}: {named}"
        )
    else:
        head = (
            f"{VOICE}: each of the {len(record.rows)} reports has {record.needed} clean copies after "
            f"{counted(len(record.runs), 'round')}"
        )
    lines = [f"{VOICE}: {SHARED_VERDICT}", head] if record.is_shared else [head]
    for row in record.rows:
        if row.copies == 0:
            continue
        needed = f"{counted(row.rounds, 'round')} needed" if row.rounds is not None else "short"
        lines.append(
            f"{VOICE}: {row.name}: p50 {row.p50:.1f} ns (q1 {row.p50_q1:.1f}, q3 {row.p50_q3:.1f}), p99 {row.p99:.1f} "
            f"ns, max {row.max:.1f} ns, {row.copies} clean copies, {needed}{drops_text(row.drops)}"
        )
    lines += [f"{VOICE}: note: {note}" for note in record.notes]
    return (1 if short else 0), lines


def rounds_dir() -> Path:
    """Return the directory of the records of the rounds in the work root of the cache."""
    return cache.work_root() / ROUNDS_DIR


def written_rounds(record: RoundsRecord, directory: Path | None = None, now: float | None = None) -> Path:
    """Write a record of rounds into the directory of the records of the rounds, prune the old ones, and return its path.

    Raises:
        RecordError: If the record cannot be written
    """
    folder = directory if directory is not None else rounds_dir()
    path = folder / f"{record.run}.json"
    try:
        folder.mkdir(parents=True, exist_ok=True)
        cache.write_atomic(path, json.dumps(asdict(record), indent=1, sort_keys=True).encode("utf-8"))
    except OSError as problem:
        raise RecordError(f"the record of the rounds {path} cannot be written: {problem}") from None
    pruned(folder, time.time() if now is None else now)
    return path


def read_rounds(name: str, directory: Path | None = None) -> RoundsRecord:
    """Return the record of rounds of a name, its file name or its path.

    Raises:
        RecordError: If no such record exists, or it does not read
    """
    folder = directory if directory is not None else rounds_dir()
    path = Path(name)
    if not path.is_file():
        path = folder / (name if name.endswith(".json") else f"{name}.json")
    try:
        value = json.loads(path.read_text(encoding="utf-8"))
        value["cores"] = tuple(value["cores"])
        value["runs"] = tuple(value["runs"])
        value["notes"] = tuple(value["notes"])
        value["rows"] = tuple(RowRecord(**row) for row in value["rows"])
        value["orders"] = tuple(tuple(order) for order in value.get("orders", ()))
        return RoundsRecord(**value)
    except (OSError, ValueError, TypeError, KeyError) as problem:
        raise RecordError(f"the record of the rounds {name} does not read from {path}: {problem}") from None

"""bench — read the reports of a bench of the tree from the JSON tail of its output (bench/bench_harness.h).

Output
    With the variable JSON_VARIABLE set to 1, a bench prints its text
    reports, then a line MARKER, then one JSON array.  The array holds one
    object for each report (emit_reports_json() of bench/bench_harness.h).
    A bench can print more text before the marker.  The reader reads the text
    after the last line MARKER, and it reads no other line.  A bench that
    does not use the reports of the harness prints no marker, and reports()
    gives None for its output.

Report
    An object of the array gives the name of the report and the count of its
    samples.  It also gives its percentiles in nanoseconds, its coefficient
    of variation (cv), its wall time and its drift of the clock.  A report
    gives more fields, and the reader keeps only the fields of Report.  reports()
    refuses a tail that is not a JSON array, and an object with no name or
    with a field that is no number.

    The fields of the pause check of the harness are optional, because a
    program built before that check gives none: pause_ns, the time that the
    measuring thread lost, and paused, 1 when a thread of the run lost more
    than the bound of the harness (the pause check of bench/bench_harness.h).
    A report with no such field reads as a report with no pause.  The field
    window_spread is optional for the same reason: the spread of the p50 of
    the windows of the run, (largest - smallest) / median (the windows of
    bench/bench_harness.h).  A report with no such field reads as a report
    with no spread.

    step_ns is optional too: one step of the clock over the calls of a sample,
    in ns of one operation.  The p50 and the p99 lie on a grid of that step.

    The fields of the steal and of the other threads are optional for the same
    reason (the pause check of bench/bench_harness.h).  steal_ticks is the sum
    of the growth of the steal ticks of the cores of the claim over the
    sampled loop, steal_cores the count of the cores with a reading at both
    ends, and stolen_cores the count of them whose steal grew.  spin_lost_ns
    is the longest time that a spinning thread did not run, spinning_threads
    and parked_threads count the other threads of each kind, and
    spin_paused_threads counts the spinning threads whose loss passed the
    bound of their window.
    A report with no such field reads as a report with no steal and no other
    thread.

    The fields of the judgment of each window are optional for the same
    reason (the judgment of each window of bench/bench_harness.h).
    window_judged is 1 when the windows judged each thread of the run,
    window_count counts the windows, clean_windows the clean ones,
    clean_windows_needed is the count that a report needs, judged_threads
    counts the other threads that the windows judged, and window_ns is the
    planned length of a window.  clean_samples, clean_p50, clean_p99 and
    clean_max are the samples of the clean windows and their percentiles,
    each zero for a report with fewer clean windows than it needs.  A report
    with no such field reads as a report that the windows did not judge.

    The fields of the steal clock are optional for the same reason (the steal
    clock of bench/bench_harness.h).  steal_source is the text "clock",
    "ticks" or "none", the source that judges the steal of the report.
    clock_steal_cores counts the cores with a whole read at both ends,
    clock_stolen_cores those of them with steal, and clock_unknown_cores the
    cores with no known steal.  clock_steal_ns is the sum of their steal and
    clock_steal_max_ns its largest part on one core.  stolen is 1 when the
    steal of the report judges it stolen: by the clock, a core that lost more
    than the bound of one clean window or has no known steal, and by the
    ticks, a tick.  window_rule is the text "spin", "park" or "none", the rule
    of the windows, and steal_unknown_windows counts the windows of the rule
    park whose steal is not known.  A report with no steal_source is stolen by
    its ticks (Report.is_stolen).

    The field host_profile is an optional text: the host profile and the
    trust of each level of the topology that the placement of the run read
    (host_profile_text() of bench/bench_harness.h).  A report of a program
    built before that field reads with an empty text.  A compare takes two
    runs with two texts as two kinds of run (assay.loop.bench_compare).

    The field end_read is an optional text: "drained" for a harness whose end
    read of each sample drains the stores first (the fenced RDTSC primitives
    of bench/bench_harness.h).  A report of a program built before that field
    reads with an empty text, and its samples ended with stores in flight, so
    its row of a call that stores reads fast.  A compare takes two runs with
    two texts as two kinds of run.

    The field tick is an optional text: "periodic" when the CPUs of the
    measuring thread take the timer tick, and "stopped" when nohz_full
    stopped it.  The tick takes time from each loop, so the bound of the lost
    time follows it (own_lost_bound_ns() of bench/bench_harness.h).
    lost_share_ppm is the share of the loop that the measuring thread lost, in
    parts of a million.  A compare takes two runs with two ticks as two kinds
    of run, and it refuses two shares that are too far apart.

    The fields indirect_branches and indirect_misses count the indirect
    branches of the measuring thread over the sampled loop, and those that the
    processor mispredicted.  mispredicted_calls is 1 for a row whose share of
    them is over the bound of the harness (the indirect branches of
    bench/bench_harness.h).  A run with no such count leaves the three out.

    The fields of the control beside the windows are optional for the same
    reason (the control of bench/bench_harness.h).  control_readings counts the
    readings, one before the first window and one after each.  slow_windows
    counts the windows with a slow reading at one of their ends, and
    slow_samples the samples of these windows.  core_ghz is the clock of the
    core, and adds_per_cycle the independent adds that the core ran in one
    cycle, each by the best reading.  slowest_chain and slowest_wide are the
    times of the two parts of the slowest reading, as a factor of the best: the
    first is over 1 for a lower clock, and only the second for other work on
    the core.  memory_ns is the median time of one read of the memory beside the
    windows.  slow_memory_windows counts the windows with slow memory reads,
    slow_memory_samples their samples, and slowest_memory is the slowest window
    as a factor of the reference.

    The fields cpu and cpu_count are optional for the same reason.  cpu is the
    CPU of the measuring thread, or -1 for none, and cpu_count counts the CPUs
    that the thread could use.  Only a count of 1 tells where the samples ran.

    The fields near_pages and far_pages are optional for the same reason, and
    a kernel with no memory nodes gives none.  They count the private memory
    of the process after its last row, in pages of 4 KiB: the pages on the
    memory node of the measuring thread, and those on the other nodes
    (NodePages of bench/bench_harness.h).  Each report of a run holds the same
    counts.

Rows
    The text of a report is one line, and it gives the percentiles in the
    columns p50, p90 and p99 (print_text() of bench/bench_harness.h).
    printed_rows() counts these lines, so a command can tell that a program
    printed rows and gave no report.

`guard selftest tests.readers.test_bench` does a test of the module.
"""

import json
import re
from dataclasses import KW_ONLY, dataclass

# The variable of the JSON tail, and the line before the tail (the output).
JSON_VARIABLE = "CRUCIBLE_BENCH_JSON"
MARKER = "=== json ==="
# The columns that only the text of a report holds (the rows).
ROW = re.compile(r"  p50= *\S+  p90= *\S+  p99=")
# The fields of a report that the reader keeps, each a number (the report).
NUMBERS = ("n", "p50", "p99", "max", "cv", "wall_ns", "drift_pct")
# The optional fields of a report, each a number, and zero when the report does not give it (the report).
OPTIONAL_NUMBERS = (
    "pause_ns",
    "paused",
    "window_spread",
    "step_ns",
    "steal_ticks",
    "steal_cores",
    "stolen_cores",
    "spin_lost_ns",
    "spinning_threads",
    "parked_threads",
    "spin_paused_threads",
    "window_judged",
    "window_count",
    "clean_windows",
    "clean_windows_needed",
    "judged_threads",
    "window_ns",
    "clean_samples",
    "clean_p50",
    "clean_p99",
    "clean_max",
    "clock_steal_cores",
    "clock_stolen_cores",
    "clock_unknown_cores",
    "clock_steal_ns",
    "clock_steal_max_ns",
    "stolen",
    "steal_unknown_windows",
    "lost_share_ppm",
    "indirect_branches",
    "indirect_misses",
    "mispredicted_calls",
    "control_readings",
    "slow_windows",
    "slow_samples",
    "core_ghz",
    "adds_per_cycle",
    "slowest_chain",
    "slowest_wide",
    "slow_memory_windows",
    "slow_memory_samples",
    "memory_ns",
    "slowest_memory",
    "cpu",
    "cpu_count",
    "near_pages",
    "far_pages",
)
# The optional text field of the host profile of a run, and empty when the report does not give it (the report).
HOST_PROFILE = "host_profile"
# The optional text field of the end read of each sample, "drained" when it drains the stores first, and empty when the
# report does not give it (the report).
END_READ = "end_read"
# The optional text fields of the source of the steal of a report ("clock", "ticks" or "none") and of the rule of its
# windows ("spin", "park" or "none"), each empty when the report does not give it (the report).
STEAL_SOURCE = "steal_source"
WINDOW_RULE = "window_rule"
# The optional text field of the timer tick of the CPUs of the measuring thread, TICK_PERIODIC or "stopped", and empty
# when the report does not give it (the report).
TICK = "tick"
TICK_PERIODIC = "periodic"
# The text fields of a report, each optional (the report).
OPTIONAL_TEXTS = (HOST_PROFILE, STEAL_SOURCE, WINDOW_RULE, END_READ, TICK)


class BenchError(ValueError):
    """The output of a bench has no JSON tail, or its tail does not have the shape of the report."""


@dataclass(frozen=True, slots=True)
class Report:
    """One report of a bench: its name, its samples, its percentiles, its variation, its wall time, its drift, its
    pause, the spread of its windows, the step of its clock, the steal of the cores of its claim, the kinds of its other threads, the
    judgment of each of its windows, the control beside them, its CPU, the pages of its process by their memory node, the
    host profile of its run, the end read of its samples and the timer tick of its CPUs."""

    name: str
    n: float
    p50: float
    p99: float
    max: float
    cv: float
    wall_ns: float
    drift_pct: float
    pause_ns: float = 0.0
    paused: float = 0.0
    window_spread: float = 0.0
    step_ns: float = 0.0
    steal_ticks: float = 0.0
    steal_cores: float = 0.0
    stolen_cores: float = 0.0
    spin_lost_ns: float = 0.0
    spinning_threads: float = 0.0
    parked_threads: float = 0.0
    spin_paused_threads: float = 0.0
    window_judged: float = 0.0
    window_count: float = 0.0
    clean_windows: float = 0.0
    clean_windows_needed: float = 0.0
    judged_threads: float = 0.0
    window_ns: float = 0.0
    clean_samples: float = 0.0
    clean_p50: float = 0.0
    clean_p99: float = 0.0
    clean_max: float = 0.0
    clock_steal_cores: float = 0.0
    clock_stolen_cores: float = 0.0
    clock_unknown_cores: float = 0.0
    clock_steal_ns: float = 0.0
    clock_steal_max_ns: float = 0.0
    stolen: float = 0.0
    steal_unknown_windows: float = 0.0
    lost_share_ppm: float = 0.0
    indirect_branches: float = 0.0
    indirect_misses: float = 0.0
    mispredicted_calls: float = 0.0
    control_readings: float = 0.0
    slow_windows: float = 0.0
    slow_samples: float = 0.0
    core_ghz: float = 0.0
    adds_per_cycle: float = 0.0
    slowest_chain: float = 0.0
    slowest_wide: float = 0.0
    slow_memory_windows: float = 0.0
    slow_memory_samples: float = 0.0
    memory_ns: float = 0.0
    slowest_memory: float = 0.0
    cpu: float = 0.0
    cpu_count: float = 0.0
    near_pages: float = 0.0
    far_pages: float = 0.0
    # The fields after the marker take a keyword only, so no list of numbers fills the text of the profile.
    _: KW_ONLY
    host_profile: str = ""
    steal_source: str = ""
    window_rule: str = ""
    end_read: str = ""
    tick: str = ""

    @property
    def is_paused(self) -> bool:
        """True when a thread of the run lost more time than the bound of the harness."""
        return self.paused > 0

    @property
    def is_window_judged(self) -> bool:
        """True when the windows of the sampled loop judged each thread of the run."""
        return self.window_judged > 0

    @property
    def is_stolen(self) -> bool:
        """True when a core of the claim lost steal over the sampled loop: the flag stolen of a report that names its
        source of steal, which holds the bound of the steal clock, or else a tick or more."""
        return self.stolen > 0 if self.steal_source else self.steal_ticks > 0


def number_of(value: dict[str, object], field: str) -> float:
    """Return one number field of a report.

    Raises:
        BenchError: If the field is no number
    """
    found = value.get(field)
    if not isinstance(found, (int, float)) or isinstance(found, bool):
        raise BenchError(f"the field {field} of the report {value['name']!r} is no number")
    return float(found)


def report_of(value: object) -> Report:
    """Return the report of one JSON object of the array (the report).

    Raises:
        BenchError: If the object has no name, a field of NUMBERS or a given field of OPTIONAL_NUMBERS is no number, or
            a given field of OPTIONAL_TEXTS is no text
    """
    if not isinstance(value, dict) or not isinstance(value.get("name"), str):
        raise BenchError(f"a report of the JSON tail has no name: {str(value)[:200]}")
    numbers = [number_of(value, field) for field in NUMBERS]
    optional = [number_of(value, field) if field in value else 0.0 for field in OPTIONAL_NUMBERS]
    texts = {}
    for field in OPTIONAL_TEXTS:
        text = value.get(field, "")
        if not isinstance(text, str):
            raise BenchError(f"the field {field} of the report {value['name']!r} is no text")
        texts[field] = text
    return Report(
        str(value["name"]),
        *numbers,
        *optional,
        host_profile=texts[HOST_PROFILE],
        steal_source=texts[STEAL_SOURCE],
        window_rule=texts[WINDOW_RULE],
        end_read=texts[END_READ],
        tick=texts[TICK],
    )


def printed_rows(output: str) -> int:
    """Return the count of the lines of an output that hold the text of a report (the rows).

    Complexity: linear in the length of the output.
    """
    return sum(ROW.search(line) is not None for line in output.splitlines())


def reports(output: str) -> tuple[Report, ...] | None:
    """Return each report of the JSON tail of the output of a bench, or None when it has no line MARKER (the output).

    Complexity: linear in the length of the output.

    Raises:
        BenchError: If the tail is no JSON array of reports
    """
    lines = output.splitlines()
    starts = [index for index, line in enumerate(lines) if line.strip() == MARKER]
    if not starts:
        return None
    tail = "\n".join(lines[starts[-1] + 1 :])
    try:
        found = json.loads(tail)
    except ValueError as problem:
        raise BenchError(f"the JSON tail of the bench does not read: {problem}") from None
    if not isinstance(found, list):
        raise BenchError("the JSON tail of the bench is no array")
    return tuple(report_of(item) for item in found)

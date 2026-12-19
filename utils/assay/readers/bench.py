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

    The field host_profile is an optional text: the host profile and the
    trust of each level of the topology that the placement of the run read
    (host_profile_text() of bench/bench_harness.h).  A report of a program
    built before that field reads with an empty text.  A compare takes two
    runs with two texts as two kinds of run (assay.loop.bench_compare).

`guard selftest tests.readers.test_bench` does a test of the module.
"""

import json
from dataclasses import KW_ONLY, dataclass

# The variable of the JSON tail, and the line before the tail (the output).
JSON_VARIABLE = "CRUCIBLE_BENCH_JSON"
MARKER = "=== json ==="
# The fields of a report that the reader keeps, each a number (the report).
NUMBERS = ("n", "p50", "p99", "max", "cv", "wall_ns", "drift_pct")
# The optional fields of a report, each a number, and zero when the report does not give it (the report).
OPTIONAL_NUMBERS = (
    "pause_ns",
    "paused",
    "window_spread",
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
)
# The optional text field of the host profile of a run, and empty when the report does not give it (the report).
HOST_PROFILE = "host_profile"


class BenchError(ValueError):
    """The output of a bench has no JSON tail, or its tail does not have the shape of the report."""


@dataclass(frozen=True, slots=True)
class Report:
    """One report of a bench: its name, its samples, its percentiles, its variation, its wall time, its drift, its
    pause, the spread of its windows, the steal of the cores of its claim, the kinds of its other threads, the
    judgment of each of its windows and the host profile of its run."""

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
    # The fields after the marker take a keyword only, so no list of numbers fills the text of the profile.
    _: KW_ONLY
    host_profile: str = ""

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
        """True when the steal of a core of the claim grew by a tick or more over the sampled loop."""
        return self.steal_ticks > 0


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
            a given field HOST_PROFILE is no text
    """
    if not isinstance(value, dict) or not isinstance(value.get("name"), str):
        raise BenchError(f"a report of the JSON tail has no name: {str(value)[:200]}")
    numbers = [number_of(value, field) for field in NUMBERS]
    optional = [number_of(value, field) if field in value else 0.0 for field in OPTIONAL_NUMBERS]
    profile = value.get(HOST_PROFILE, "")
    if not isinstance(profile, str):
        raise BenchError(f"the field {HOST_PROFILE} of the report {value['name']!r} is no text")
    return Report(str(value["name"]), *numbers, *optional, host_profile=profile)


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

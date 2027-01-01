"""The test of the reader of the reports of a bench (assay.readers.bench).

`guard selftest tests.readers.test_bench` runs the test.  Each case writes one line.  Exit 0 when each case holds,
else 1.

The cases read a planted output with text, a marker and a JSON tail, and an output with no marker.  They hold each
refusal.
"""

import json

from assay.core import testing
from assay.readers import bench as bench_reader

REPORT = {
    "name": "try_push",
    "batch": 1,
    "n": 1000,
    "cpu": 88,
    "p50": 7.0,
    "p99": 10.5,
    "max": 142.0,
    "cv": 0.021,
    "wall_ns": 2.5e8,
    "drift_pct": 0.3,
}


def read_cases(expect: testing.Expect) -> None:
    """Hold the reports of the last JSON tail of an output (the output, the report)."""
    tail = json.dumps([REPORT, dict(REPORT, name="try_pop", cv=0.07)])
    output = f"try_push: p50=7 ns\n{bench_reader.MARKER}\n[]\nmore text\n{bench_reader.MARKER}\n{tail}\n"
    found = bench_reader.reports(output) or ()
    expect(
        "the reader reads the tail after the last marker, and keeps the fields of a report",
        [item.name for item in found] == ["try_push", "try_pop"] and found[0].p50 == 7.0 and found[1].cv == 0.07,
    )
    expect("an output with no marker gives None", bench_reader.reports("try_push: p50=7 ns\n") is None)
    row = "  try_push         p50=    7.0ns  p90=    8.2ns  p99=   10.5ns  p99.9= 12.01µs  n=1000"
    windows = "     └─ [clean windows 252 of 256, 5848 us each, 0 judged threads] clean p50=7.0ns clean p99=10.5ns"
    expect(
        "each line with the text of a report is a row, and no other line that names a percentile is one",
        bench_reader.printed_rows(f"{row}\n{windows}\n{row}\ntry_push: p50=7 ns\n") == 2
        and bench_reader.printed_rows("") == 0,
    )
    paused = json.dumps([dict(REPORT, pause_ns=2_400_000, thread_delay_ns=0, paused=1), REPORT])
    first, second = bench_reader.reports(f"{bench_reader.MARKER}\n{paused}\n") or (None, None)
    expect(
        "a report with the fields of the pause check gives them, and a report with none reads as no pause",
        first is not None
        and second is not None
        and first.pause_ns == 2_400_000
        and first.is_paused
        and second.pause_ns == 0
        and not second.is_paused,
    )
    stolen = json.dumps(
        [
            dict(
                REPORT,
                steal_ticks=2,
                steal_cores=3,
                stolen_cores=1,
                spin_lost_ns=40_000,
                spinning_threads=2,
                parked_threads=1,
                spin_paused_threads=1,
            ),
            REPORT,
        ]
    )
    first, second = bench_reader.reports(f"{bench_reader.MARKER}\n{stolen}\n") or (None, None)
    expect(
        "a report with the fields of the steal gives them, and a report with none reads as no steal",
        first is not None
        and second is not None
        and first.is_stolen
        and (first.steal_cores, first.stolen_cores, first.spin_lost_ns) == (3, 1, 40_000)
        and (first.spinning_threads, first.parked_threads, first.spin_paused_threads) == (2, 1, 1)
        and not second.is_stolen
        and second.steal_cores == 0
        and second.spin_paused_threads == 0,
    )
    clocked = json.dumps(
        [
            dict(REPORT, steal_ticks=2, steal_source="clock", stolen=0, clock_steal_max_ns=50_000, window_rule="park"),
            dict(REPORT, steal_ticks=0, steal_source="clock", stolen=1, clock_unknown_cores=1, window_rule="none"),
        ]
    )
    first, second = bench_reader.reports(f"{bench_reader.MARKER}\n{clocked}\n") or (None, None)
    expect(
        "a report that names the steal clock as its source is stolen by its flag and not by its ticks, and it gives "
        "the rule of its windows",
        first is not None
        and second is not None
        and not first.is_stolen
        and first.clock_steal_max_ns == 50_000
        and first.window_rule == "park"
        and second.is_stolen
        and second.clock_unknown_cores == 1
        and second.steal_source == "clock",
    )
    text = "host-0123456789abcdef.profile measured sibling=contradicted l3-group=measured die=declared node=declared"
    profiled = json.dumps([dict(REPORT, host_profile=text), REPORT])
    first, second = bench_reader.reports(f"{bench_reader.MARKER}\n{profiled}\n") or (None, None)
    expect(
        "a report gives the text of its host profile, and a report of an older build gives an empty text",
        first is not None and second is not None and first.host_profile == text and second.host_profile == "",
    )
    drained = json.dumps([dict(REPORT, end_read="drained"), REPORT])
    first, second = bench_reader.reports(f"{bench_reader.MARKER}\n{drained}\n") or (None, None)
    expect(
        "a report gives the end read of its samples, and a report of an older build gives an empty text",
        first is not None and second is not None and first.end_read == "drained" and second.end_read == "",
    )
    ticked = json.dumps([dict(REPORT, tick="periodic", lost_share_ppm=5400), REPORT])
    first, second = bench_reader.reports(f"{bench_reader.MARKER}\n{ticked}\n") or (None, None)
    expect(
        "a report gives the timer tick of its CPUs and its lost share, and a report of an older build gives neither",
        first is not None
        and second is not None
        and (first.tick, first.lost_share_ppm) == (bench_reader.TICK_PERIODIC, 5400.0)
        and (second.tick, second.lost_share_ppm) == ("", 0.0),
    )
    counted = json.dumps([dict(REPORT, indirect_branches=1000, indirect_misses=670, mispredicted_calls=1), REPORT])
    first, second = bench_reader.reports(f"{bench_reader.MARKER}\n{counted}\n") or (None, None)
    expect(
        "a report gives its indirect branches with their mark, and a report of a host with no counter gives zeros",
        first is not None
        and second is not None
        and (first.indirect_branches, first.indirect_misses, first.mispredicted_calls) == (1000.0, 670.0, 1.0)
        and (second.indirect_branches, second.indirect_misses, second.mispredicted_calls) == (0.0, 0.0, 0.0),
    )
    control = {"control_readings": 41, "slow_windows": 2, "slow_samples": 50, "core_ghz": 2.2, "adds_per_cycle": 3.9}
    memory = {"slow_memory_windows": 3, "slow_memory_samples": 70, "memory_ns": 110.5, "slowest_memory": 4.6}
    held = json.dumps([dict(REPORT, **control, **memory, slowest_chain=1.0, slowest_wide=1.8), REPORT])
    first, second = bench_reader.reports(f"{bench_reader.MARKER}\n{held}\n") or (None, None)
    expect(
        "a report gives the control beside its windows, and a report of an older build gives zeros",
        first is not None
        and second is not None
        and (first.control_readings, first.slow_windows, first.slow_samples) == (41.0, 2.0, 50.0)
        and (first.core_ghz, first.adds_per_cycle) == (2.2, 3.9)
        and (first.slowest_chain, first.slowest_wide) == (1.0, 1.8)
        and (first.slow_memory_windows, first.slow_memory_samples) == (3.0, 70.0)
        and (first.memory_ns, first.slowest_memory) == (110.5, 4.6)
        and (second.control_readings, second.slow_windows, second.core_ghz) == (0.0, 0.0, 0.0),
    )
    bare = {name: value for name, value in REPORT.items() if name not in ("cpu", "cpu_count")}
    placed = json.dumps([dict(bare, cpu=226, cpu_count=1), dict(bare, cpu=-1, cpu_count=8), bare])
    places = [(item.cpu, item.cpu_count) for item in bench_reader.reports(f"{bench_reader.MARKER}\n{placed}\n") or ()]
    expect(
        f"a report gives its CPU and the count of its CPUs, and zeros when it has no such field: {places}",
        places == [(226.0, 1.0), (-1.0, 8.0), (0.0, 0.0)],
    )


def refusal_cases(expect: testing.Expect) -> None:
    """Hold the refusal of a tail that does not read, and of a bad report."""
    for name, output in (
        ("a tail that is not JSON", f"{bench_reader.MARKER}\n[{{\n"),
        ("a tail that is no array", f"{bench_reader.MARKER}\n{{}}\n"),
        ("a report with no name", f'{bench_reader.MARKER}\n[{{"n": 1}}]\n'),
        ("a report with a field that is no number", f"{bench_reader.MARKER}\n{json.dumps([dict(REPORT, cv='low')])}\n"),
        (
            "a report with a pause that is no number",
            f"{bench_reader.MARKER}\n{json.dumps([dict(REPORT, paused=True)])}\n",
        ),
        (
            "a report with a host profile that is no text",
            f"{bench_reader.MARKER}\n{json.dumps([dict(REPORT, host_profile=3)])}\n",
        ),
        (
            "a report with a source of steal that is no text",
            f"{bench_reader.MARKER}\n{json.dumps([dict(REPORT, steal_source=1)])}\n",
        ),
        (
            "a report with an end read that is no text",
            f"{bench_reader.MARKER}\n{json.dumps([dict(REPORT, end_read=True)])}\n",
        ),
    ):
        try:
            bench_reader.reports(output)
            expect(f"the reader refuses {name}", False)
        except bench_reader.BenchError:
            expect(f"the reader refuses {name}", True)


def main(argv: list[str]) -> int:
    """Run each case, and return 0 when each case holds."""
    return testing.run(__name__.removeprefix("assay."), argv, (read_cases, refusal_cases))

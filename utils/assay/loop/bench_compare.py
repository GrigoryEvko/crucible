"""bench_compare — compare two records of runs of a bench, and refuse a run that is not valid (`loop bench --compare`).

The compare
    compared() gives the exit and the lines of the compare of two records of
    assay.loop.bench_record.  It refuses a pair with a run that is not
    valid, with each reason of the run and its steal time in ms.  It also
    refuses a pair of two targets, two hosts, two counts of cores or two
    sets of report names.  For a valid pair it gives one line for each
    report: the p50, the p99 and the max of A and of B, the change of the
    p50 in percent, and the cv of each run.  A change of the p50 inside the
    larger cv of the two runs gives no decision, because one run of each
    cannot tell such a change from noise.

Usage
    loop bench --compare RUN_A RUN_B

    RUN is the name of a record, such as 20261211T140203-bench_philox-3fa9,
    or the path of its file.  Exit 0 for a compare, 1 for a refusal, and 2
    for a record that does not read.

`guard selftest tests.loop.test_bench_compare` does a test of the module.
"""

from collections.abc import Mapping

from assay.loop import bench_record

VOICE = "loop bench"
PERCENT = 100.0


def number(report: Mapping[str, float | str], key: str) -> float:
    """Return a number field of a report of a record, or 0.0."""
    value = report.get(key, 0.0)
    return float(value) if isinstance(value, int | float) else 0.0


def change_pct(before: float, after: float) -> float:
    """Return the change from before to after in percent, or 0.0 when before is 0."""
    return (after - before) / before * PERCENT if before else 0.0


def refusals(first: bench_record.RunRecord, second: bench_record.RunRecord) -> list[str]:
    """Return each reason why two records do not compare: a run that is not valid, or two runs of different kinds."""
    found: list[str] = []
    for label, record in (("A", first), ("B", second)):
        if not record.is_valid:
            found.append(f"the run {label} ({record.run}) is not valid: {'; '.join(record.reasons)}")
    if first.target != second.target:
        found.append(f"the runs are of two targets, {first.target} and {second.target}")
    if first.host != second.host:
        found.append(f"the runs are on two hosts, {first.host} and {second.host}")
    if len(first.cores) != len(second.cores):
        found.append(f"the runs have {len(first.cores)} and {len(second.cores)} cores")
    if sorted(first.report_map()) != sorted(second.report_map()):
        found.append("the runs give two sets of report names")
    return found


def compared(first: bench_record.RunRecord, second: bench_record.RunRecord) -> tuple[int, list[str]]:
    """Return the exit and the lines of the compare of two records of runs (the compare)."""
    refused = refusals(first, second)
    if refused:
        lines = [f"{VOICE}: REFUSED, {reason}" for reason in refused]
        return 1, [*lines, f"{VOICE}: compare only valid runs of one kind: run the bench again, or run an A/B"]
    lines = [f"{VOICE}: compare {first.run} (A) with {second.run} (B), on {first.host}"]
    first_map, second_map = first.report_map(), second.report_map()
    for name in sorted(first_map):
        before, after = first_map[name], second_map[name]
        change = change_pct(number(before, "p50"), number(after, "p50"))
        noise = max(number(before, "cv"), number(after, "cv")) * PERCENT
        verdict = "no decision: the change is inside the noise of one run" if abs(change) <= noise else "a change"
        lines.append(
            f"{VOICE}: {name}: p50 {number(before, 'p50'):.1f} -> {number(after, 'p50'):.1f} ns ({change:+.2f} %), "
            f"p99 {number(before, 'p99'):.1f} -> {number(after, 'p99'):.1f} ns, max {number(before, 'max'):.1f} -> "
            f"{number(after, 'max'):.1f} ns, cv {number(before, 'cv'):.4f} and {number(after, 'cv'):.4f}: {verdict}"
        )
    return 0, lines


def compare_main(first: str, second: str) -> int:
    """Read two records by their names, print the compare, and return its exit (the usage)."""
    try:
        records = (bench_record.read_record(first), bench_record.read_record(second))
    except bench_record.RecordError as problem:
        print(f"{VOICE}: {problem}")
        return 2
    status, lines = compared(*records)
    for line in lines:
        print(line)
    return status

"""bench_compare — compare two records of runs of a bench, and refuse a run that is not valid (`loop bench --compare`).

The compare
    compared() gives the exit and the lines of the compare of two records of
    assay.loop.bench_record.  It refuses a pair with a run that is not
    valid, with each reason of the run and its steal time in ms.  It also
    refuses a pair of two targets, two hosts, two counts of cores or two
    sets of report names.  A busy host is only a note of a run on fenced
    cores (the judgment of assay.loop.bench_record), so the compare also
    refuses a pair whose shares of the other processes of the host are more
    than OTHERS_GAP_PCT points apart, or not known.  For a valid pair it gives one line for each
    report: the p50, the p99 and the max of A and of B, the change of the
    p50 in percent, and the cv of each run.  A change of the p50 inside the
    larger cv of the two runs gives no decision, because one run of each
    cannot tell such a change from noise.

The A/B
    ab_runs() runs two programs on one claim of cores in the order A B, B
    A, A B, B A, one pair at a time, so a drift of the host goes to the two
    sides alike.  A run that is not valid goes with its reasons, and its
    pair runs again.  The A/B stops at `pairs` valid pairs, or after
    pairs * AB_RUN_FACTOR pairs.  ab_lines() refuses fewer than `pairs`
    valid pairs.  For each report it gives the median p50 of A and of B
    over the valid pairs, the change of the medians, and the range of the
    change of each pair.  It decides only when each pair changes in one
    direction.  It also gives the range of the shares of the other processes
    of the host over the runs of the valid pairs.  `loop bench --ab` of
    assay.loop.bench holds the claim, and
    it takes only a group of cores with no steal in the record.

Usage
    loop bench --compare RUN_A RUN_B
    loop bench --ab --a PATH --b PATH [--pairs N] TARGET

    RUN is the name of a record, such as 20261211T140203-bench_philox-3fa9,
    or the path of its file.  PATH is a build directory of the bench
    preset, or the program of the bench.  N is AB_PAIRS by default.  Exit 0
    for a compare or an A/B, 1 for a refusal, and 2 for a usage error or a
    record that does not read.

`guard selftest tests.loop.test_bench_compare` does a test of the module.
"""

import statistics
from collections.abc import Callable, Mapping
from dataclasses import dataclass

from assay.loop import bench_record

VOICE = "loop bench"
PERCENT = 100.0
# The largest gap of the shares of the other processes of the host between two runs that compare, in points (the
# compare).  A busy host is a note on fenced cores, so this gap bounds its effect on a compare.
OTHERS_GAP_PCT = 25.0
# The pairs of an A/B by default, the most pairs that an A/B runs for each pair that it needs, and the order of the two
# programs in four runs, which cancels a drift of the host (the A/B).
AB_PAIRS = 5
AB_RUN_FACTOR = 2
AB_ORDER = ("A", "B", "B", "A")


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
    shares = (first.others_pct, second.others_pct)
    if shares[0] is None or shares[1] is None:
        shown = " and ".join("not known" if share is None else f"{share:.1f} %" for share in shares)
        found.append(f"the share of the other processes of the host is not known for a run: A {shown} B")
    elif abs(shares[0] - shares[1]) > OTHERS_GAP_PCT:
        found.append(
            f"the other processes used {shares[0]:.1f} % of the host in A and {shares[1]:.1f} % in B, more than "
            f"{OTHERS_GAP_PCT:g} points apart, so the load of the host differs too much between the runs"
        )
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


# ── The A/B ────────────────────────────────────────────────────────────────


@dataclass(frozen=True, slots=True)
class AbResult:
    """The runs of an A/B: the valid pairs of records (A, B), and each dropped record."""

    pairs: tuple[tuple[bench_record.RunRecord, bench_record.RunRecord], ...]
    dropped: tuple[bench_record.RunRecord, ...]


def ab_runs(
    run_one: Callable[[str], bench_record.RunRecord], pairs: int, say: Callable[[str], None] = print
) -> AbResult:
    """Run the programs A and B in the order of AB_ORDER until `pairs` valid pairs, or a limit of runs (the A/B).

    `run_one` runs the program A or B one time on the claim of the caller, and it gives the record of the run.  A pair
    counts only when its two runs are valid.  A run that is not valid is dropped with its reasons, and its pair runs
    again.  The limit is pairs * AB_RUN_FACTOR pairs.  Complexity: at most 2 * pairs * AB_RUN_FACTOR runs.
    """
    valid: list[tuple[bench_record.RunRecord, bench_record.RunRecord]] = []
    dropped: list[bench_record.RunRecord] = []
    step = 0
    while len(valid) < pairs and step < 2 * pairs * AB_RUN_FACTOR:
        order = AB_ORDER[step % len(AB_ORDER) : step % len(AB_ORDER) + 2]
        step += 2
        records = {label: run_one(label) for label in order}
        bad = [record for record in records.values() if not record.is_valid]
        for record in bad:
            say(f"{VOICE}: the run {record.run} is dropped: {'; '.join(record.reasons)}")
        if bad:
            dropped += bad
            continue
        valid.append((records["A"], records["B"]))
    return AbResult(tuple(valid), tuple(dropped))


def ab_lines(result: AbResult, pairs: int) -> tuple[int, list[str]]:
    """Return the exit and the lines of the verdict of an A/B (the A/B).

    The verdict refuses fewer than `pairs` valid pairs.  For each report it gives the median p50 of A and of B, the
    change of the medians, and the range of the change of each pair.  It decides only when each pair changes in one
    direction.
    """
    if len(result.pairs) < pairs:
        refusal = (
            f"{VOICE}: REFUSED, the A/B has {len(result.pairs)} valid pairs of the {pairs} that it needs, and it "
            f"dropped {len(result.dropped)} runs: run it again on a quiet host"
        )
        return 1, [refusal]
    lines = [f"{VOICE}: the A/B has {len(result.pairs)} valid pairs, and it dropped {len(result.dropped)} runs"]
    named = ", ".join(f"{first.run} and {second.run}" for first, second in result.pairs)
    for name in sorted(result.pairs[0][0].report_map()):
        kept = [
            (first.report_map()[name], second.report_map()[name])
            for first, second in result.pairs
            if name in first.report_map() and name in second.report_map()
        ]
        changes = [change_pct(number(before, "p50"), number(after, "p50")) for before, after in kept]
        if not changes:
            continue
        median_a = statistics.median(number(before, "p50") for before, _ in kept)
        median_b = statistics.median(number(after, "p50") for _, after in kept)
        if all(change > 0 for change in changes):
            verdict = "B is slower in each pair"
        elif all(change < 0 for change in changes):
            verdict = "B is faster in each pair"
        else:
            verdict = "no decision: the pairs change in both directions"
        lines.append(
            f"{VOICE}: {name}: median p50 {median_a:.1f} (A) and {median_b:.1f} (B) ns, "
            f"{change_pct(median_a, median_b):+.2f} %, pairs from {min(changes):+.2f} to {max(changes):+.2f} %: "
            f"{verdict}"
        )
    lines.append(f"{VOICE}: the records of the valid pairs (A and B): {named}")
    lines.append(shares_line(result))
    return 0, lines


def shares_line(result: AbResult) -> str:
    """Return the line of the range of the shares of the other processes of the host over the runs of the valid pairs."""
    shares = [record.others_pct for pair in result.pairs for record in pair]
    known = [share for share in shares if share is not None]
    unknown = len(shares) - len(known)
    missing = f", and not known for {unknown} runs" if unknown else ""
    if not known:
        return f"{VOICE}: the share of the other processes of the host is not known for the runs of the valid pairs"
    return (
        f"{VOICE}: the other processes used from {min(known):.1f} to {max(known):.1f} % of the host in the runs of "
        f"the valid pairs{missing}"
    )

"""bench_compare — compare two records of runs of a bench, and refuse a run that is not valid (`loop bench --compare`).

The compare
    compared() gives the exit and the lines of the compare of two records of
    assay.loop.bench_record.  It refuses a pair with a run that is not
    valid, with each reason of the run and its steal time in ms.  It also
    refuses a pair of two targets, two hosts, two host profiles or trusts,
    two counts of cores or two sets of report names.  The host profile of a
    report is the text of the trust that the placement of its run read
    (assay.readers.bench), so the rows of two placements never compare as
    equal.  It also refuses a pair of two end reads: a run whose end read of
    each sample drains the stores first, and a run of a harness with no such
    drain, whose rows of calls that store read fast.  It refuses a run whose
    claim shared its L3 groups too (assay.loop.bench_groups).  A busy host is only a
    note of a run on fenced cores (the judgment of assay.loop.bench_record),
    so the compare also refuses a pair whose shares of the other processes of
    the host are more than OTHERS_GAP_PCT points apart, or not known.

    The timer tick takes a share of each loop on a CPU that takes it, such as a
    CPU of a scale run (own_lost_bound_ns() of bench/bench_harness.h).  So the
    compare refuses a pair of two ticks, and with the tick it refuses a report
    whose two lost shares are more than LOST_SHARE_GAP_PCT points apart.  It
    also refuses a pair of two memory policies, because a run with no policy
    can hold pages of a far memory node (assay.loop.bench_nodes).

    For a valid pair it gives one line for each report: the p50, the p99 and the max
    of A and of B, the change of the p50 in percent, and the cv of each run.
    A change of the p50 inside the larger cv of the two runs gives no
    decision, because one run of each cannot tell such a change from noise.

The A/B
    ab_runs() runs two programs on one claim of cores in the order A B, B
    A, A B, B A, one pair at a time, so a drift of the host goes to the two
    sides alike.  A pair counts for a report when the two copies of the
    report are clean: each run is usable, and neither drops the report (the
    judgment of assay.loop.bench_record), and their lost shares are near
    enough (the compare).  A pair whose two runs give two host profiles, two
    end reads, two ticks or two memory policies counts for no report.  A run
    that does not count, such a pair and each drop of a report are said with
    their reasons.  The A/B stops when each report has `pairs` clean pairs, after
    pairs * AB_RUN_FACTOR pairs, or when a report cannot reach its clean
    pairs in the pairs that are left.  ab_lines() refuses a report with fewer than `pairs` clean
    pairs, and it names each such report.  For each report it gives the
    median p50 of A and of B over its clean pairs, the change of the
    medians, and the range of the change of each pair.  It decides only
    when each pair changes in one direction.  It also gives the range of
    the shares of the other processes of the host over the usable runs.
    The p50 of a copy that the windows judged is the p50 of its clean
    windows (copy_number of assay.loop.bench_record).  For a report whose
    copies the windows judged, the line gives the share of the clean windows
    of each side over its clean pairs.  When the two shares are more than
    CLEAN_SHARE_GAP_PCT points apart, the line marks the report SUSPECT: the
    windows that drop follow one side, which is a bias of the compare.
    `loop bench --ab` of assay.loop.bench holds one claim for each run of
    the A/B.

Rows with two states
    The p50 of some rows, such as a call of 1 us on a pool, takes one of two
    values in each run.  The median of a few runs then jumps from one value to
    the other, and the pairs of an A/B do not change in one direction.  This
    module does not decide such a row.  The way to decide it has these steps:
      1. Link each program in at least three orders of its sections
         (--shuffle-sections=SEED of the linker), because the order alone can
         move such a row.
      2. Run the programs in turn, at least four times for each order.
      3. Inside each order, take the change of the mean of the p50.  The
         mean of these changes is the result.
      4. Do a permutation test.  Mix the runs of the two programs inside each
         order some thousand times.  The chance is the share of the mixes
         whose result is at least as far from zero.
    A table of 100 rows holds about one row with a chance of 0.01 by luck, so
    run such a row again before a decision.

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
from assay.readers import bench as bench_reader

VOICE = "loop bench"
PERCENT = 100.0
# The largest gap of the shares of the other processes of the host between two runs that compare, in points (the
# compare).  A busy host is a note on fenced cores, so this gap bounds its effect on a compare.
OTHERS_GAP_PCT = 25.0
# The pairs of an A/B by default, the most pairs that an A/B runs for each pair that it needs, and the order of the two
# programs in four runs, which cancels a drift of the host (the A/B).
AB_PAIRS = bench_record.ROUNDS
AB_RUN_FACTOR = bench_record.ROUND_FACTOR
AB_ORDER = ("A", "B", "B", "A")
# The largest gap of the shares of the clean windows of the two sides of an A/B, in points, above which the report is
# suspect (the A/B).
CLEAN_SHARE_GAP_PCT = 10.0
# The largest gap of the lost shares of two copies of a report on CPUs with the timer tick, in points (the compare).
LOST_SHARE_GAP_PCT = 0.2
# The parts of a million in one percent, for the field lost_share_ppm of a report.
PPM_OF_PERCENT = 10_000.0


def number(report: Mapping[str, float | str], key: str) -> float:
    """Return a number field of a report of a record, or 0.0."""
    value = report.get(key, 0.0)
    return float(value) if isinstance(value, int | float) else 0.0


def change_pct(before: float, after: float) -> float:
    """Return the change from before to after in percent, or 0.0 when before is 0."""
    return (after - before) / before * PERCENT if before else 0.0


def texts_of(record: bench_record.RunRecord, field: str) -> tuple[str, ...]:
    """Return each text of a field of the reports of a record, sorted, with "" for a report with none."""
    return tuple(sorted({str(report.get(field, "")) for report in record.reports}))


def texts_apart(first: bench_record.RunRecord, second: bench_record.RunRecord, field: str) -> str | None:
    """Return the texts of a field of two records as one text, or None when the two records give the same texts."""
    texts = (texts_of(first, field), texts_of(second, field))
    if texts[0] == texts[1]:
        return None
    return " and ".join(", ".join(repr(text) for text in found) or "none" for found in texts)


def kind_refusals(first: bench_record.RunRecord, second: bench_record.RunRecord) -> list[str]:
    """Return each reason why two records measured in two ways: two host profiles or trusts, two end reads, two ticks, or
    two memory policies."""
    found: list[str] = []
    profiles = texts_apart(first, second, bench_reader.HOST_PROFILE)
    if profiles is not None:
        found.append(f"the runs placed their threads under two host profiles or trusts, {profiles}")
    end_reads = texts_apart(first, second, bench_reader.END_READ)
    if end_reads is not None:
        found.append(
            f"the samples of the runs ended with two end reads, {end_reads}: a harness with no drain of the stores "
            "reads a row of a call that stores fast"
        )
    ticks = texts_apart(first, second, bench_reader.TICK)
    if ticks is not None:
        found.append(
            f"the runs ran on CPUs with two states of the timer tick, {ticks}: the tick takes a part of a loop"
        )
    if first.memory != second.memory:
        policies = " and ".join(record.memory or "none" for record in (first, second))
        found.append(
            f"the runs had two memory policies, {policies}: only one of them keeps the pages near the cores of a run"
        )
    return found


def loss_refusal(before: Mapping[str, float | str], after: Mapping[str, float | str]) -> str | None:
    """Return the reason why two copies of a report on CPUs with the timer tick do not compare: their lost shares are
    more than LOST_SHARE_GAP_PCT points apart.  Return None for each other pair (the compare)."""
    if any(report.get(bench_reader.TICK, "") != bench_reader.TICK_PERIODIC for report in (before, after)):
        return None
    share_a, share_b = (number(report, "lost_share_ppm") / PPM_OF_PERCENT for report in (before, after))
    if abs(share_a - share_b) <= LOST_SHARE_GAP_PCT:
        return None
    return (
        f"the measuring thread lost {share_a:.2f} % of the loop of {before['name']} in A and {share_b:.2f} % in B, more "
        f"than {LOST_SHARE_GAP_PCT:g} points apart"
    )


def refusals(first: bench_record.RunRecord, second: bench_record.RunRecord) -> list[str]:
    """Return each reason why two records do not compare: a run that is not valid, or two runs of different kinds."""
    found: list[str] = []
    for label, record in (("A", first), ("B", second)):
        if not record.is_valid:
            found.append(
                f"the run {label} ({record.run}) is not valid: {'; '.join((*record.reasons, *record.drop_lines()))}"
            )
        if record.is_shared:
            found.append(f"in the run {label} ({record.run}), {bench_record.SHARED_VERDICT}")
    if first.target != second.target:
        found.append(f"the runs are of two targets, {first.target} and {second.target}")
    if first.host != second.host:
        found.append(f"the runs are on two hosts, {first.host} and {second.host}")
    found.extend(kind_refusals(first, second))
    if len(first.cores) != len(second.cores):
        found.append(f"the runs have {len(first.cores)} and {len(second.cores)} cores")
    if sorted(first.report_map()) != sorted(second.report_map()):
        found.append("the runs give two sets of report names")
    others = second.report_map()
    losses = [
        loss_refusal(report, others[name]) for name, report in sorted(first.report_map().items()) if name in others
    ]
    found.extend(loss for loss in losses if loss is not None)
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


Pair = tuple[bench_record.RunRecord, bench_record.RunRecord]
ReportPair = tuple[dict[str, float | str], dict[str, float | str]]


def clean_share_pct(reports: list[dict[str, float | str]]) -> float | None:
    """Return the clean windows of the copies of one side of an A/B as a share of their windows, in percent, or None
    when the windows judged none of them (the A/B)."""
    judged = [report for report in reports if number(report, "window_judged") > 0]
    windows = sum(number(report, "window_count") for report in judged)
    if not judged or windows <= 0:
        return None
    return PERCENT * sum(number(report, "clean_windows") for report in judged) / windows


def clean_share_text(kept: list[ReportPair]) -> str:
    """Return the text of the shares of the clean windows of the two sides of the clean pairs of a report, with the
    mark SUSPECT when they are more than CLEAN_SHARE_GAP_PCT points apart, or "" when the windows judged no copy (the
    A/B)."""
    share_a = clean_share_pct([before for before, _ in kept])
    share_b = clean_share_pct([after for _, after in kept])
    if share_a is None or share_b is None:
        return ""
    text = f", clean windows {share_a:.1f} % (A) and {share_b:.1f} % (B)"
    if abs(share_a - share_b) > CLEAN_SHARE_GAP_PCT:
        text += (
            f", SUSPECT: the shares are more than {CLEAN_SHARE_GAP_PCT:g} points apart, so the windows that drop "
            "follow one side"
        )
    return text


@dataclass(frozen=True, slots=True)
class AbResult:
    """The runs of an A/B: each pair of records (A, B) that it ran, in the order of the runs."""

    pairs: tuple[Pair, ...]

    def names(self) -> list[str]:
        """Return the name of each report of the usable runs, in the order of their first run."""
        return bench_record.report_names([record for pair in self.pairs for record in pair])

    def clean_pairs(self, name: str) -> list[ReportPair]:
        """Return the reports of a name of each pair whose two copies are clean, under one host profile, one end read
        and one tick, with lost shares that are near enough (the A/B)."""
        kept: list[ReportPair] = []
        for first, second in self.pairs:
            if kind_refusals(first, second):
                continue
            before, after = first.clean_report(name), second.clean_report(name)
            if before is not None and after is not None and loss_refusal(before, after) is None:
                kept.append((before, after))
        return kept

    def is_done(self, pairs: int) -> bool:
        """True when the runs gave a report, and each report has `pairs` clean pairs."""
        names = self.names()
        return bool(names) and all(len(self.clean_pairs(name)) >= pairs for name in names)


def ab_runs(
    run_one: Callable[[str], bench_record.RunRecord], pairs: int, say: Callable[[str], None] = print
) -> AbResult:
    """Run the programs A and B in the order of AB_ORDER until each report has `pairs` clean pairs (the A/B).

    `run_one` runs the program A or B one time on the claim of the caller, and it gives the record of the run.  A pair
    counts for a report when the two copies of the report are clean (RunRecord.clean_report of
    assay.loop.bench_record) and their lost shares are near enough (loss_refusal), and a pair of two host profiles, two
    end reads, two ticks or two memory policies counts for no report (kind_refusals).  A run that does not count, such a
    pair and each drop of a report are said with their reasons.  The runs stop at pairs * AB_RUN_FACTOR pairs, at a run
    that is final (is_final of assay.loop.bench_record), or when a report cannot reach its clean pairs in the pairs that
    are left.  Complexity: at most 2 * pairs * AB_RUN_FACTOR runs.
    """
    ran: list[Pair] = []
    while len(ran) < pairs * AB_RUN_FACTOR:
        step = 2 * len(ran)
        order = AB_ORDER[step % len(AB_ORDER) : step % len(AB_ORDER) + 2]
        records: dict[str, bench_record.RunRecord] = {}
        final: bench_record.RunRecord | None = None
        for label in order:
            records[label] = run_one(label)
            if bench_record.is_final(records[label]):
                final = records[label]
                break
        if final is not None:
            say(f"{VOICE}: the A/B stops at {final.run}: a run more does not change its exit, its pin or its reports")
            break
        for record in records.values():
            if not record.is_usable:
                say(f"{VOICE}: the run {record.run} does not count: {'; '.join(record.reasons)}")
            for line in record.drop_lines():
                say(f"{VOICE}: in the run {record.run}, {line}")
        kinds = kind_refusals(records["A"], records["B"])
        if kinds and all(record.is_usable for record in records.values()):
            named = f"{records['A'].run} and {records['B'].run}"
            say(f"{VOICE}: the pair {named} counts for no report: {'; '.join(kinds)}")
        for name in bench_record.report_names([records["A"], records["B"]]) if not kinds else ():
            before, after = records["A"].clean_report(name), records["B"].clean_report(name)
            loss = loss_refusal(before, after) if before is not None and after is not None else None
            if loss is not None:
                say(f"{VOICE}: the pair {records['A'].run} and {records['B'].run} does not count for a report: {loss}")
        ran.append((records["A"], records["B"]))
        result = AbResult(tuple(ran))
        if result.is_done(pairs):
            break
        left = pairs * AB_RUN_FACTOR - len(ran)
        hopeless = [name for name in result.names() if len(result.clean_pairs(name)) + left < pairs]
        if hopeless:
            say(
                f"{VOICE}: the A/B stops: the reports {', '.join(hopeless)} cannot reach {pairs} clean pairs, with "
                f"{bench_record.counted(left, 'pair')} left"
            )
            break
    return AbResult(tuple(ran))


def ab_lines(result: AbResult, pairs: int) -> tuple[int, list[str]]:
    """Return the exit and the lines of the verdict of an A/B (the A/B).

    The verdict refuses an A/B with no report, and an A/B in which a report has fewer than `pairs` clean pairs, and
    the refusal names each such report.  For each report it gives the median p50 of A and of B over its clean pairs,
    the change of the medians, and the range of the change of each pair.  It decides only when each pair changes in
    one direction.
    """
    names = result.names()
    if not names:
        return 1, [f"{VOICE}: REFUSED, the A/B ran {len(result.pairs)} pairs and gave no report: run it again"]
    short = {name: len(result.clean_pairs(name)) for name in names if len(result.clean_pairs(name)) < pairs}
    if short:
        named = ", ".join(f"{name} ({count} of {pairs} clean pairs)" for name, count in short.items())
        refusal = (
            f"{VOICE}: REFUSED, {len(short)} of {len(names)} reports fell short after {len(result.pairs)} pairs of at "
            f"most {pairs * AB_RUN_FACTOR}: {named}.  Run the A/B again on a quiet host"
        )
        return 1, [refusal]
    lines = [f"{VOICE}: each of the {len(names)} reports has {pairs} clean pairs after {len(result.pairs)} pairs"]
    if any(record.is_shared for pair in result.pairs for record in pair):
        lines.insert(0, f"{VOICE}: {bench_record.SHARED_VERDICT}")
    for name in sorted(names):
        kept = result.clean_pairs(name)
        changes = [
            change_pct(bench_record.copy_number(before, "p50"), bench_record.copy_number(after, "p50"))
            for before, after in kept
        ]
        median_a = statistics.median(bench_record.copy_number(before, "p50") for before, _ in kept)
        median_b = statistics.median(bench_record.copy_number(after, "p50") for _, after in kept)
        if all(change > 0 for change in changes):
            verdict = "B is slower in each pair"
        elif all(change < 0 for change in changes):
            verdict = "B is faster in each pair"
        else:
            verdict = "no decision: the pairs change in both directions"
        lines.append(
            f"{VOICE}: {name}: median p50 {median_a:.1f} (A) and {median_b:.1f} (B) ns over {len(kept)} clean pairs, "
            f"{change_pct(median_a, median_b):+.2f} %, pairs from {min(changes):+.2f} to {max(changes):+.2f} %: "
            f"{verdict}{clean_share_text(kept)}"
        )
    named = ", ".join(f"{first.run} and {second.run}" for first, second in result.pairs)
    lines.append(f"{VOICE}: the records of the pairs (A and B): {named}")
    lines.append(shares_line(result))
    return 0, lines


def shares_line(result: AbResult) -> str:
    """Return the line of the range of the shares of the other processes of the host over the usable runs."""
    shares = [record.others_pct for pair in result.pairs for record in pair if record.is_usable]
    known = [share for share in shares if share is not None]
    unknown = len(shares) - len(known)
    missing = f", and not known for {unknown} runs" if unknown else ""
    if not known:
        return f"{VOICE}: the share of the other processes of the host is not known for the usable runs"
    return (
        f"{VOICE}: the other processes used from {min(known):.1f} to {max(known):.1f} % of the host in the usable "
        f"runs{missing}"
    )

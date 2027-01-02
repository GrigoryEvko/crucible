"""The test of the compare of two records of runs of a bench (assay.loop.bench_compare).

`guard selftest tests.loop.test_bench_compare` runs the test.  Each case writes
one line.  Exit 0 when each case holds, else 1.

The compare must refuse a pair with a run that is not valid, with its
reasons and its steal time, and a pair of two kinds of runs.  For a valid
pair it must give the change of each report, and no decision for a change
inside the noise of one run.
"""

from dataclasses import replace
from pathlib import Path

from assay.core import testing
from assay.loop import bench, bench_compare, bench_record

STEAL = "the cores lost 40 ms to steal (cpu228 40 ms): the hypervisor ran other work on their host cores"


def record_of(name: str, p50: float, cv: float = 0.01) -> bench_record.RunRecord:
    """Return a planted valid record of a run with one report."""
    report: dict[str, float | str] = {"name": "push", "p50": p50, "p99": p50 * 1.2, "max": p50 * 2, "cv": cv}
    return bench_record.RunRecord(
        name, "bench_a", "/tree", "abc", "def", "host", (224,), {"cpu224": 0.0}, 1.0, 0, (report,), ()
    )


def profiled(record: bench_record.RunRecord, text: str) -> bench_record.RunRecord:
    """Return the record with the text of a host profile in each of its reports."""
    return replace(record, reports=tuple({**report, "host_profile": text} for report in record.reports))


def drained(record: bench_record.RunRecord) -> bench_record.RunRecord:
    """Return the record with the end read of a harness that drains the stores of each sample in each report."""
    return replace(record, reports=tuple({**report, "end_read": "drained"} for report in record.reports))


def ticked(record: bench_record.RunRecord, lost_ppm: float, tick: str = "periodic") -> bench_record.RunRecord:
    """Return the record with the timer tick of its CPUs and the lost share of its loop in each of its reports."""
    fields: dict[str, float | str] = {"tick": tick, "lost_share_ppm": lost_ppm}
    return replace(record, reports=tuple({**report, **fields} for report in record.reports))


def refusal_cases(expect: testing.Expect) -> None:
    """Hold the refusals: a run that is not valid, and two runs of different kinds."""
    first = record_of("a", 10.0)
    stolen = replace(record_of("b", 9.0), reasons=(STEAL,), stolen_ms={"cpu228": 40.0})
    status, lines = bench_compare.compared(first, stolen)
    expect(
        f"a pair with a run that is not valid is refused with its reason and its steal time: {lines[0]}",
        status == 1
        and lines[0].startswith("loop bench: REFUSED, the run B (b) is not valid: the cores lost 40 ms to steal")
        and "cpu228 40 ms" in lines[0],
    )
    kinds = {
        "two targets": replace(record_of("b", 9.0), target="bench_b"),
        "two hosts": replace(record_of("b", 9.0), host="other"),
        "two counts of cores": replace(record_of("b", 9.0), cores=(224, 226)),
        "two sets of report names": replace(record_of("b", 9.0), reports=({"name": "pop", "p50": 9.0},)),
        "two host profiles": profiled(record_of("b", 9.0), "host-1.profile measured sibling=contradicted"),
    }
    for label, other in kinds.items():
        status, lines = bench_compare.compared(first, other)
        expect(f"a pair of {label} is refused: {lines[0]}", status == 1 and "REFUSED" in lines[0])
    status, lines = bench_compare.compared(first, replace(record_of("b", 9.0), others_pct=40.0))
    expect(
        f"a pair whose shares of the other processes are more than 25 points apart is refused with both: {lines[0]}",
        status == 1 and "1.0 % of the host in A and 40.0 % in B, more than 25 points apart" in lines[0],
    )
    status, lines = bench_compare.compared(first, replace(record_of("b", 9.0), others_pct=None))
    expect(f"a pair with no known share of a run is refused: {lines[0]}", status == 1 and "not known" in lines[0])
    status, _lines = bench_compare.compared(first, replace(record_of("b", 9.0), others_pct=26.0))
    expect("a pair whose shares are 25 points apart compares", status == 0)
    text = "host-1.profile measured sibling=declared"
    status, lines = bench_compare.compared(profiled(first, text), profiled(record_of("b", 9.0), text))
    expect(f"a pair under one host profile compares: {lines[0]}", status == 0)
    status, lines = bench_compare.compared(profiled(first, text), record_of("b", 9.0))
    expect(
        f"a pair with a run of a build that gives no host profile is refused with both: {lines[0]}",
        status == 1 and "two host profiles or trusts, 'host-1.profile measured sibling=declared' and ''" in lines[0],
    )
    status, lines = bench_compare.compared(first, drained(record_of("b", 9.0)))
    expect(
        f"a pair of a run with no drain of the stores and a run with it is refused with both end reads: {lines[0]}",
        status == 1 and "the samples of the runs ended with two end reads, '' and 'drained'" in lines[0],
    )
    status, lines = bench_compare.compared(drained(first), drained(record_of("b", 9.0)))
    expect(f"a pair whose two runs drain the stores compares: {lines[0]}", status == 0)
    status, lines = bench_compare.compared(ticked(first, 5400.0), ticked(record_of("b", 9.0), 7400.0))
    expect(f"a pair whose loops lost 0.54 % and 0.74 % to the tick compares: {lines[0]}", status == 0)
    status, lines = bench_compare.compared(ticked(first, 5400.0), ticked(record_of("b", 9.0), 7500.0))
    expect(
        f"a pair whose lost shares are more than 0.2 points apart is refused with both: {lines[0]}",
        status == 1 and "lost 0.54 % of the loop of push in A and 0.75 % in B, more than 0.2 points apart" in lines[0],
    )
    status, lines = bench_compare.compared(ticked(first, 5400.0), ticked(record_of("b", 9.0), 10.0, "stopped"))
    expect(
        f"a pair of a run with the tick and a run with no tick is refused: {lines[0]}",
        status == 1 and "two states of the timer tick, 'periodic' and 'stopped'" in lines[0],
    )


def change_cases(expect: testing.Expect) -> None:
    """Hold the lines of a valid pair: the change of each report, and no decision inside the noise."""
    status, lines = bench_compare.compared(record_of("a", 10.0), record_of("b", 9.0))
    expect(
        f"a valid pair gives the change of the p50 and a decision for a change past the noise: {lines[1]}",
        status == 0 and "p50 10.0 -> 9.0 ns (-10.00 %)" in lines[1] and lines[1].endswith(": a change"),
    )
    status, lines = bench_compare.compared(record_of("a", 10.0, 0.05), record_of("b", 9.8, 0.05))
    expect(
        f"a change inside the larger cv of the two runs gives no decision: {lines[1]}",
        status == 0 and "no decision" in lines[1],
    )


def ab_cases(expect: testing.Expect) -> None:
    """Hold the A/B: the order A B, B A, a run that does not count, a pair of two host profiles, the refusal and the
    verdict."""
    order: list[str] = []
    stolen_at = {3}

    def run_one(label: str) -> bench_record.RunRecord:
        """Give a record of a planted run: B is 10 % slower, and the fourth run lost time to steal."""
        order.append(label)
        record = record_of(f"run{len(order)}", 10.0 if label == "A" else 11.0)
        return replace(record, reasons=(STEAL,)) if len(order) in stolen_at else record

    said: list[str] = []
    result = bench_compare.ab_runs(run_one, 2, said.append)
    status, lines = bench_compare.ab_lines(result, 2)
    expect(
        f"an A/B runs A B then B A, counts no pair with a run that does not count, runs one pair more, and decides "
        f"when each pair changes in one direction: {order} {lines}",
        order == ["A", "B", "B", "A", "A", "B"]
        and len(result.pairs) == 3
        and len(result.clean_pairs("push")) == 2
        and said == [f"loop bench: the run run3 does not count: {STEAL}"]
        and status == 0
        and "B is slower in each pair" in lines[1]
        and "over 2 clean pairs" in lines[1]
        and lines[-1] == "loop bench: the other processes used from 1.0 to 1.0 % of the host in the usable runs",
    )
    order.clear()
    stolen_at.update(range(1, 100))
    result = bench_compare.ab_runs(run_one, 2, said.append)
    status, lines = bench_compare.ab_lines(result, 2)
    expect(
        f"an A/B with no usable run stops at its limit and refuses: {len(order)} runs, {lines[0]}",
        len(order) == 2 * 2 * bench_compare.AB_RUN_FACTOR and status == 1 and "REFUSED" in lines[0],
    )

    def run_dropped(label: str) -> bench_record.RunRecord:
        """Give a record of a run with the reports push and pop, whose report pop B drops for a pause each time."""
        record = record_of(f"{label}{len(order)}", 10.0)
        both = replace(record, reports=(*record.reports, {**record.reports[0], "name": "pop"}))
        order.append(label)
        return replace(both, drops={"pop": bench_record.DROP_PAUSE}) if label == "B" else both

    order.clear()
    result = bench_compare.ab_runs(run_dropped, 2, said.append)
    status, lines = bench_compare.ab_lines(result, 2)
    expect(
        f"an A/B counts each report apart, stops when a report cannot reach its clean pairs in the pairs that are "
        f"left, and the refusal names that report: {lines[0]} {said[-1]}",
        len(result.pairs) == 2 * bench_compare.AB_RUN_FACTOR - 2 + 1
        and len(result.clean_pairs("push")) == len(result.pairs)
        and status == 1
        and lines[0]
        == "loop bench: REFUSED, 1 of 2 reports fell short after 5 pairs of at most 6: pop (0 of 2 clean pairs).  "
        "Run the A/B again on a quiet host"
        and said[-1] == "loop bench: the A/B stops: the reports pop cannot reach 2 clean pairs, with 1 pair left",
    )
    final_order: list[str] = []

    def run_final(label: str) -> bench_record.RunRecord:
        """Give a record of a run that stopped with the status 3."""
        final_order.append(label)
        return replace(record_of(f"f{len(final_order)}", 10.0), exit=3)

    result = bench_compare.ab_runs(run_final, 2, said.append)
    expect(
        "an A/B stops at a run with an exit other than 0",
        final_order == ["A"] and result.pairs == () and "the A/B stops at f1" in said[-1],
    )
    mixed = bench_compare.AbResult(
        ((record_of("a1", 10.0), record_of("b1", 11.0)), (record_of("a2", 10.0), record_of("b2", 9.5)))
    )
    status, lines = bench_compare.ab_lines(mixed, 2)
    expect(
        f"pairs that change in both directions give no decision: {lines[1]}",
        status == 0 and "no decision" in lines[1],
    )

    def judged(record: bench_record.RunRecord, clean: int, clean_p50: float) -> bench_record.RunRecord:
        """Give the record with a report that the windows judged: clean of 50 windows, and the p50 of the clean."""
        fields = {"window_judged": 1, "window_count": 50, "clean_windows": clean, "clean_p50": clean_p50}
        return replace(record, reports=tuple({**report, **fields} for report in record.reports))

    near = bench_compare.AbResult(
        (
            (judged(record_of("a1", 10.0), 45, 9.0), judged(record_of("b1", 11.0), 42, 9.9)),
            (judged(record_of("a2", 10.0), 44, 9.0), judged(record_of("b2", 11.0), 41, 9.9)),
        )
    )
    status, lines = bench_compare.ab_lines(near, 2)
    expect(
        f"an A/B of judged copies compares the p50 of their clean windows and gives the share of the clean windows "
        f"of each side: {lines[1]}",
        status == 0
        and "median p50 9.0 (A) and 9.9 (B) ns" in lines[1]
        and lines[1].endswith("B is slower in each pair, clean windows 89.0 % (A) and 83.0 % (B)"),
    )
    apart = bench_compare.AbResult(
        (
            (judged(record_of("a1", 10.0), 45, 9.0), judged(record_of("b1", 11.0), 35, 9.9)),
            (judged(record_of("a2", 10.0), 44, 9.0), judged(record_of("b2", 11.0), 34, 9.9)),
        )
    )
    status, lines = bench_compare.ab_lines(apart, 2)
    expect(
        f"an A/B whose two sides keep shares of clean windows more than 10 points apart marks the report SUSPECT: "
        f"{lines[1]}",
        status == 0
        and "clean windows 89.0 % (A) and 69.0 % (B), SUSPECT: the shares are more than 10 points apart" in lines[1],
    )
    order.clear()
    stolen_at.clear()
    said.clear()

    def run_profiled(label: str) -> bench_record.RunRecord:
        """Give a record of a planted run: the B of the first pair ran under another host profile."""
        record = run_one(label)
        return profiled(record, "host-2.profile measured") if len(order) == 2 else record

    result = bench_compare.ab_runs(run_profiled, 2, said.append)
    expect(
        f"an A/B counts a pair whose two runs give two host profiles for no report, and runs one pair more: {said}",
        len(result.pairs) == 3
        and len(result.clean_pairs("push")) == 2
        and [first.run for first, _second in result.pairs][1:] == ["run4", "run5"]
        and len(said) == 1
        and said[0].startswith(
            "loop bench: the pair run1 and run2 counts for no report: the runs placed their threads"
        ),
    )
    order.clear()
    said.clear()

    def run_undrained(label: str) -> bench_record.RunRecord:
        """Give a record of a planted run: each B drains the stores of its samples, and each A does not."""
        record = run_one(label)
        return drained(record) if label == "B" else record

    result = bench_compare.ab_runs(run_undrained, 2, said.append)
    status, lines = bench_compare.ab_lines(result, 2)
    expect(
        f"an A/B of a program with no drain of the stores and one with it counts no pair and refuses: {lines[0]}",
        len(result.clean_pairs("push")) == 0
        and status == 1
        and "push (0 of 2 clean pairs)" in lines[0]
        and "counts for no report: the samples of the runs ended with two end reads" in said[0],
    )
    order.clear()
    said.clear()

    def run_ticked(label: str) -> bench_record.RunRecord:
        """Give a record of a planted run with the tick: the loop of the B of the first pair lost 1 % more."""
        record = run_one(label)
        return ticked(record, 15000.0 if len(order) == 2 else 5000.0)

    result = bench_compare.ab_runs(run_ticked, 2, said.append)
    expect(
        f"an A/B does not count a pair whose loops lost shares more than 0.2 points apart, and runs one more: {said}",
        len(result.pairs) == 3
        and len(result.clean_pairs("push")) == 2
        and len(said) == 1
        and "does not count for a report: the measuring thread lost 0.50 % of the loop of push in A" in said[0],
    )


def parse_cases(expect: testing.Expect) -> None:
    """Hold the words of --ab: the two paths, the pairs, the cores and the target, and each refusal."""
    request = bench.parse_ab(["--a", "x", "--b", "y", "--pairs", "7", "--cores", "2", "--at-most", "170", "bench_a"])
    expect(
        "--ab reads its two paths, its pairs, its cores, the time of its claim and its target",
        request == bench.AbRequest(Path("x"), Path("y"), 7, "bench_a", bench.CoreCount(2), at_most_s=170.0),
    )
    refused = []
    for words in (["--a", "x", "bench_a"], ["--a", "x", "--b", "y"], ["--a", "x", "--b", "y", "--pairs", "0", "t"]):
        try:
            bench.parse_ab(words)
            refused.append(False)
        except bench.BenchError:
            refused.append(True)
    expect("--ab refuses no --b, no target, and no pair", all(refused))


def main(argv: list[str]) -> int:
    """Run each case, and return 0 when each case holds."""
    return testing.run(__name__.removeprefix("assay."), argv, (refusal_cases, change_cases, ab_cases, parse_cases))

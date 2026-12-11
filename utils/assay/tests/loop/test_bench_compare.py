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
    """Hold the A/B: the order A B, B A, a dropped run with its pair run again, the refusal and the verdict."""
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
        f"an A/B runs A B then B A, drops a run with steal with its pair, runs the pair again, and decides when each "
        f"pair changes in one direction: {order} {lines}",
        order == ["A", "B", "B", "A", "A", "B"]
        and len(result.pairs) == 2
        and [record.run for record in result.dropped] == ["run3"]
        and said == [f"loop bench: the run run3 is dropped: {STEAL}"]
        and status == 0
        and "B is slower in each pair" in lines[1]
        and lines[-1]
        == "loop bench: the other processes used from 1.0 to 1.0 % of the host in the runs of the valid pairs",
    )
    order.clear()
    stolen_at.update(range(1, 100))
    result = bench_compare.ab_runs(run_one, 2, said.append)
    status, lines = bench_compare.ab_lines(result, 2)
    expect(
        f"an A/B with fewer valid pairs than it needs stops at its limit and refuses: {len(order)} runs, {lines[0]}",
        len(order) == 2 * 2 * bench_compare.AB_RUN_FACTOR and status == 1 and "REFUSED" in lines[0],
    )
    mixed = bench_compare.AbResult(
        ((record_of("a1", 10.0), record_of("b1", 11.0)), (record_of("a2", 10.0), record_of("b2", 9.5))), ()
    )
    status, lines = bench_compare.ab_lines(mixed, 2)
    expect(
        f"pairs that change in both directions give no decision: {lines[1]}",
        status == 0 and "no decision" in lines[1],
    )


def parse_cases(expect: testing.Expect) -> None:
    """Hold the words of --ab: the two paths, the pairs, the cores and the target, and each refusal."""
    request = bench.parse_ab(["--a", "x", "--b", "y", "--pairs", "7", "--cores", "2", "bench_a"])
    expect(
        "--ab reads its two paths, its pairs, its cores and its target",
        request == bench.AbRequest(Path("x"), Path("y"), 7, "bench_a", bench.CoreCount(2)),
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

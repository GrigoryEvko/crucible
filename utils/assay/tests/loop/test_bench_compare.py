"""The test of the compare of two records of runs of a bench (assay.loop.bench_compare).

`guard selftest tests.loop.test_bench_compare` runs the test.  Each case writes
one line.  Exit 0 when each case holds, else 1.

The compare must refuse a pair with a run that is not valid, with its
reasons and its steal time, and a pair of two kinds of runs.  For a valid
pair it must give the change of each report, and no decision for a change
inside the noise of one run.
"""

from dataclasses import replace

from assay.core import testing
from assay.loop import bench_compare, bench_record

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


def main(argv: list[str]) -> int:
    """Run each case, and return 0 when each case holds."""
    return testing.run(__name__.removeprefix("assay."), argv, (refusal_cases, change_cases))

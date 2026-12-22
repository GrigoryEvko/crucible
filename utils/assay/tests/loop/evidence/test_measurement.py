"""The test of the runner of the kind measurement (assay.loop.evidence.measurement).

`guard selftest tests.loop.evidence.test_measurement` runs the test.  Each case writes one line.  Exit 0 when each case
holds, else 1.

The cases hold the judgment of a run: a run that counts, each reason of a run that does not count, and each failure.
They also run three planted benches through the runner, with a planted load of the host.  One gets its target, one
keeps its failure, and one has no room in the budget.  The planted benches are shell scripts.  The case then uses a
shell and taskset from PATH.
"""

import contextlib
import dataclasses
import json
import os
import shutil
import tempfile
from pathlib import Path

from assay.core import cache, proc, testing
from assay.loop import bench, bench_record
from assay.loop.evidence import measurement, targets
from assay.loop.evidence import store as evidence_store
from assay.readers import bench as bench_reader

RULE = targets.MEASUREMENT.rule
CORE_FACTS = (("cores", "0"), ("reserved", "no"), ("slice", "none"))
REPORT = {"name": "try_push", "n": 100, "p50": 7.0, "p99": 9.0, "max": 20.0, "cv": 0.01, "wall_ns": 1e6, "drift_pct": 0}


def completed(status: int, out: str = "") -> proc.Completed:
    """Return a planted result of a command with an exit status and a standard output."""
    command = proc.Command(["planted"], timeout_s=proc.QUICK_S)
    return proc.Completed(command, status << 8, out.encode(), b"planted error\n", 1.0, 1.0, 0.0, 0)


def tail(cv: float, spread: float = 0.0) -> str:
    """Return the output of a planted bench with one report of a coefficient of variation and a spread of windows."""
    return f"try_push: p50=7 ns\n{bench_reader.MARKER}\n{json.dumps([dict(REPORT, cv=cv, window_spread=spread)])}\n"


def judged_cases(expect: testing.Expect) -> None:
    """Hold the judgment of one run (the run)."""

    def judge(result: proc.Completed | None, share: float | None, name: str = "bench_a") -> measurement.Judged:
        return measurement.judged(measurement.Ran(("planted",), result, 1.0, share), CORE_FACTS, name)

    counted = judge(completed(0, tail(0.01)), 2.0)
    facts = dict(counted.facts)
    expect(
        "a quiet run with a small variation counts, with its variation, its spread, its share and its core, and no "
        "mark",
        counted.quantity == 1.0
        and not counted.failure
        and facts.get("cv") == "0.0100"
        and facts.get("spread") == "0.0000"
        and facts.get("others_pct") == "2.0"
        and facts.get("cores") == "0"
        and "mark" not in facts,
    )
    for name, result, word in (
        ("a coefficient of variation", completed(0, tail(0.2)), "coefficient of variation 0.2000"),
        ("a spread of the windows", completed(0, tail(0.01, 0.08)), "spread of the windows 0.0800"),
    ):
        again = judge(result, 2.0)
        again_facts = dict(again.facts)
        expect(
            f"a quiet run with {name} above 5 % counts, with the mark {measurement.AGAIN_MARK} and its reason, and "
            "keeps its spread, because such a variation asks for a second run and does not refuse the run",
            again.quantity == 1.0
            and not again.failure
            and again_facts.get("mark") == measurement.AGAIN_MARK
            and word in again_facts.get("again", "")
            and "skip" not in again_facts
            and again_facts.get("spread") == f"{0.08 if 'spread' in name else 0.0:.4f}",
        )
    for name, result, share, word in (
        ("a busy host", completed(0, tail(0.01)), 50.0, "other processes"),
        ("a host with no busy time", completed(0, tail(0.01)), None, "no busy time"),
    ):
        verdict = judge(result, share)
        expect(
            f"a run on {name} does not count, and gives the reason",
            verdict.quantity == 0.0 and not verdict.failure and word in dict(verdict.facts).get("skip", ""),
        )
    stolen = measurement.judged(
        measurement.Ran(("planted",), completed(0, tail(0.01)), 1.0, 2.0, {224: 30.0}), CORE_FACTS, "bench_a"
    )
    expect(
        "a run on a core that lost time to steal does not count, and gives the steal time",
        stolen.quantity == 0.0
        and "steal" in dict(stolen.facts).get("skip", "")
        and dict(stolen.facts).get("steal_ms") == "30",
    )
    unstolen = measurement.judged(
        measurement.Ran(("planted",), completed(0, tail(0.01)), 1.0, 2.0, {224: 0.0}), CORE_FACTS, "bench_a"
    )
    expect("a run with no steal time counts", unstolen.quantity == 1.0 and dict(unstolen.facts).get("steal_ms") == "0")
    paused_tail = f"{bench_reader.MARKER}\n{json.dumps([dict(REPORT, pause_ns=2_400_000, paused=1)])}\n"
    paused = measurement.judged(
        measurement.Ran(("planted",), completed(0, paused_tail), 1.0, 2.0, {224: 0.0}), CORE_FACTS, "bench_a"
    )
    expect(
        "a run with a report over the bound of the pause check does not count, and gives the pause",
        paused.quantity == 0.0 and "2.40 ms to a pause" in dict(paused.facts).get("skip", ""),
    )
    for writer in sorted(bench_record.PROFILE_WRITERS):
        plain = judge(completed(0, "plain text\n"), 2.0, writer)
        expect(
            f"a quiet run of {writer}, which writes the host profile, counts with no JSON tail",
            plain.quantity == 1.0 and not plain.failure and dict(plain.facts).get("reports") == "0",
        )
    failures: tuple[tuple[str, proc.Completed | None, str], ...] = (
        ("a quiet run of a bench with no JSON tail", completed(0, "plain text\n"), "no report of the harness"),
        ("a quiet run with an empty JSON tail", completed(0, f"{bench_reader.MARKER}\n[\n]\n"), "no report"),
        ("a run at its time limit", None, "limit"),
        ("a run with the status 3", completed(3, tail(0.01)), "status 3"),
        ("a run with a JSON tail that does not read", completed(0, f"{bench_reader.MARKER}\n[{{\n"), "does not read"),
    )
    for name, failed, word in failures:
        verdict = judge(failed, 2.0)
        expect(f"{name} is a failure", verdict.quantity == 0.0 and word in verdict.failure)


def selection_cases(expect: testing.Expect) -> None:
    """Hold the selection of the next bench: the minimum runs of the call, then the minimum evidence (the budget)."""
    first = measurement.Measured("bench_a", Path("a"), "key-a", 0.0, 3.0, 1.0)
    second = measurement.Measured("bench_b", Path("b"), "key-b", 2.0, 3.0, 1.0)
    first.runs_now = 4
    expect(
        "a bench with less runs in the call goes first, also with more evidence",
        measurement.next_measured([first, second], 60.0) is second,
    )
    second.runs_now = 4
    expect(
        "of two benches with the same runs in the call, the bench with less evidence goes first",
        measurement.next_measured([first, second], 60.0) is first,
    )
    expect(
        "no bench goes when no run fits in the remaining time", measurement.next_measured([first, second], 0.5) is None
    )


def planted_bench(directory: Path, name: str, script: str, shell: str) -> Path:
    """Write a planted bench: an executable shell script, and return its path."""
    path = directory / name
    path.write_text(f"#!{shell}\n{script}\n", encoding="utf-8")
    path.chmod(0o755)
    return path


def run_cases(expect: testing.Expect) -> None:
    """Run three planted benches through the runner with a quiet planted host (the selection, the budget).

    The planted host has a share of 1 % and no steal time, so a loaded host of the test does not change a verdict.
    """
    shell = shutil.which("sh")
    has_tools = shell is not None and shutil.which("taskset") is not None
    expect("PATH gives a shell and taskset for the planted benches", has_tools)
    if shell is None or not has_tools:
        return
    core = str(min(os.sched_getaffinity(0)))
    with tempfile.TemporaryDirectory(prefix="evidence-measurement-") as directory, cache.scratch_root():
        root = Path(directory)
        store = evidence_store.EvidenceStore(root / "store")
        output = tail(0.01).replace("\n", "\\n")
        quiet = planted_bench(root, "bench_quiet", f"printf '{output}'", shell)
        failing = planted_bench(root, "bench_fail", "exit 3", shell)

        def quiet_run(path: Path, where: bench.Placement, cwd: Path, limit_s: float) -> measurement.Ran:
            return dataclasses.replace(measurement.run_once(path, where, cwd, limit_s), others_pct=1.0, stolen=None)

        chosen = [
            measurement.Measured("bench_quiet", quiet, "key-quiet", 0.0, 2.0, 0.1, bench.CoreCount(2)),
            measurement.Measured("bench_fail", failing, "key-fail", 0.0, 2.0, 0.1),
            measurement.Measured("bench_long", quiet, "key-long", 0.0, 2.0, 1000.0),
        ]
        where = bench.Placement((int(core),), bench.Reserved(), ("taskset", "-c", core))
        claims: list[tuple[str, int]] = []

        def place(count: bench.CoreCount) -> contextlib.AbstractContextManager[bench.Placement]:
            claims.append(("claim", count.value))
            return contextlib.nullcontext(where)

        outcome = measurement.run_benches(store, chosen, 60.0, place, root, quiet_run)
        passed = store.read(RULE, "key-quiet")
        failed = store.read(RULE, "key-fail")
        expect(
            f"a quiet bench gets its target in runs that count: {outcome}",
            passed is not None and passed.value == 2.0 and len(passed.samples) == 2 and outcome.counted == 2,
        )
        expect(
            f"each run takes a claim of the cores of its bench, and a bench of two cores claims two: {claims}",
            sorted(claims) == [("claim", 1), ("claim", 2), ("claim", 2)],
        )
        facts = {} if failed is None or failed.failure is None else dict(failed.failure.facts)
        expect(
            "a failing bench keeps its failure with its status and the command that runs it again",
            failed is not None
            and failed.failure is not None
            and facts.get("status") == "3"
            and failed.failure.rerun == ("taskset", "-c", core, str(failing))
            and outcome.failures == ("bench_fail",),
        )
        expect(
            "a bench whose run does not fit in the budget does not run, and the outcome gives the reason",
            store.read(RULE, "key-long") is None and "no room" in outcome.reason,
        )
        record = evidence_store.Record(RULE, "bench_quiet", "key", 1.0, passed.samples if passed is not None else ())
        expect(
            "the time of one run is the mean wall time of the samples, or the first estimate with no sample",
            measurement.run_time(None) == measurement.FIRST_RUN_S and 0.0 < measurement.run_time(record) < 60.0,
        )


def main(argv: list[str]) -> int:
    """Run each case, and return 0 when each case holds."""
    return testing.run(__name__.removeprefix("assay."), argv, (judged_cases, selection_cases, run_cases))

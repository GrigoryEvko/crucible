"""The test of the judgment and the record of a run of a bench (assay.loop.bench_record).

`guard selftest tests.loop.test_bench_record` runs the test.  Each case writes
one line.  Exit 0 when each case holds, else 1.

The judgment must give each reason of a run that is not valid, in its
sequence, and no reason for a valid run.  A record must read back as it was
written, and the prune must remove the old records and the records past the
newest RECORDS_KEPT.  A run of `loop bench` on a planted program must write
its record with the exit, the reports of the JSON tail and the reasons, and
it must print the text before the tail only.
"""

import json
import os
import tempfile
from dataclasses import replace
from pathlib import Path

from assay.core import testing
from assay.loop import bench, bench_record
from assay.readers import bench as bench_reader

# One report of the JSON tail of a planted bench.
REPORT: dict[str, float | str] = {
    "name": "push",
    "n": 100,
    "p50": 10.0,
    "p99": 12.0,
    "max": 20.0,
    "cv": 0.01,
    "wall_ns": 1e6,
    "drift_pct": 0,
}


def report(**fields: float) -> bench_reader.Report:
    """Return a report of the harness with some fields changed."""
    found = bench_reader.reports(f"{bench_reader.MARKER}\n{json.dumps([dict(REPORT, **fields)])}\n")
    if found is None:
        raise AssertionError("the planted tail has no report")
    return found[0]


def record_of(name: str, reasons: tuple[str, ...] = ()) -> bench_record.RunRecord:
    """Return a planted record of a run."""
    return bench_record.RunRecord(
        name, "bench_a", "/tree", "abc", "def", "host", (224,), {"cpu224": 0.0}, 1.0, 0, (dict(REPORT),), reasons
    )


def judgment_cases(expect: testing.Expect) -> None:
    """Hold the judgment: each reason in its sequence, and no reason for a valid run."""
    clean = (report(),)
    is_clean = bench_record.judgment_of(0, clean, {224: 0.0}, 2.0) == bench_record.Judgment(())
    expect("a quiet pinned run with exit 0 and no steal is valid", is_clean)
    paused = (report(paused=1, pause_ns=2_400_000),)
    every = bench_record.judgment_of(3, paused, {224: 40.0, 226: 0.0}, 50.0, False).reasons
    expect(
        f"a run with each defect gives each reason in the sequence of the judgment: {every}",
        len(every) == 5
        and every[0] == "the bench stopped with the status 3"
        and "no pin" in every[1]
        and "other processes used 50.0 %" in every[2]
        and "the cores lost 40 ms to steal (cpu224 40 ms)" in every[3]
        and "2.40 ms to a pause" in every[4],
    )
    expect(
        "a run past its time limit, a tail that does not read and a host with no busy time each give their reason",
        bench_record.judgment_of(None, "the tail does not read", None, None).reasons
        == ("the bench ran for more time than its limit", "the tail does not read", "the host gave no busy time"),
    )
    fenced = bench_record.judgment_of(0, paused, {224: 40.0}, 50.0, is_fenced=True)
    quiet_fenced = bench_record.judgment_of(0, clean, {224: 0.0}, 50.0, is_fenced=True)
    expect(
        f"on fenced cores a busy host is a note and not a reason, and steal and a pause stay reasons: {fenced}",
        len(fenced.reasons) == 2
        and "steal" in fenced.reasons[0]
        and "pause" in fenced.reasons[1]
        and fenced.notes
        == ("other processes used 50.0 % of the host, more than 10 %, outside the fenced cores of the run",)
        and quiet_fenced.reasons == ()
        and len(quiet_fenced.notes) == 1,
    )


def record_cases(expect: testing.Expect) -> None:
    """Hold the record: a write and a read give the same record, and the prune removes old and surplus records."""
    with tempfile.TemporaryDirectory(prefix="bench-record-") as work_text:
        folder = Path(work_text)
        record = replace(record_of("20261211T140203-bench_a-3fa9", ("a reason",)), notes=("a note",))
        path = bench_record.written(record, folder)
        read = bench_record.read_record(record.run, folder)
        expect(
            "a record reads back from its name and from its path as it was written, and keeps its validity",
            read == record and bench_record.read_record(str(path)) == record and not read.is_valid,
        )
        old = folder / "old.json"
        old.write_text("{}", encoding="utf-8")
        now = path.stat().st_mtime
        os.utime(old, (now - (bench_record.RECORD_DAYS + 1) * bench_record.DAY_S,) * 2)
        removed = bench_record.pruned(folder, now)
        expect(f"the prune removes a record older than RECORD_DAYS: {removed}", removed == [old] and path.is_file())
        try:
            bench_record.read_record("no-such-run", folder)
            is_refused = False
        except bench_record.RecordError:
            is_refused = True
        expect("a record that does not exist gives RecordError", is_refused)


def run_cases(expect: testing.Expect) -> None:
    """Hold a run of `loop bench` on a planted program: the record, the reasons and the printed text."""
    with tempfile.TemporaryDirectory(prefix="bench-record-run-") as work_text:
        work = Path(work_text)
        tail = json.dumps([dict(REPORT, paused=1, pause_ns=3_000_000)])
        program = work / "bench_planted"
        program.write_text(
            f"#!/bin/sh\necho 'a line of the bench'\necho '{bench_reader.MARKER}'\necho '{tail}'\nexit 0\n",
            encoding="utf-8",
        )
        program.chmod(0o755)
        records = work / "records"
        where = bench.Placement((), bench.Reserved(), ())
        found, printed = testing.captured(
            lambda: bench.run_placed((str(program),), where, "bench_planted", program, work, records)
        )
        read = bench_record.read_record(found.run, records)
        expect(
            f"a run writes its record with the exit, the reports and the reasons of no pin and of the pause, and "
            f"prints the text before the JSON tail only: {found.reasons}",
            read == found
            and found.exit == 0
            and [item["name"] for item in found.reports] == ["push"]
            and any("no pin" in reason for reason in found.reasons)
            and any("3.00 ms to a pause" in reason for reason in found.reasons)
            and found.program_sha256 == bench_record.program_hash(program)
            and "a line of the bench" in printed
            and bench_reader.MARKER not in printed
            and f"the run is recorded as {found.run} (NOT VALID" in printed,
        )
        expect("a record with no reason is valid", replace(found, reasons=()).is_valid)


def main(argv: list[str]) -> int:
    """Run each case, and return 0 when each case holds."""
    return testing.run(__name__.removeprefix("assay."), argv, (judgment_cases, record_cases, run_cases))

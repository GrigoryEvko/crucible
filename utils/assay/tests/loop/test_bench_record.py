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


def report(**fields: float | str) -> bench_reader.Report:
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
    """Hold the judgment: each reason in its sequence, each drop, and no reason for a valid run."""
    clean = (report(),)
    is_clean = bench_record.judgment_of(0, clean, {224: 0.0}, 2.0) == bench_record.Judgment(())
    expect("a quiet pinned run with exit 0 and no steal is valid", is_clean)
    paused = (report(paused=1, pause_ns=2_400_000),)
    judged = bench_record.judgment_of(3, paused, {224: 40.0, 226: 0.0}, 50.0, False)
    every = judged.reasons
    expect(
        f"a run with each defect gives each reason in the sequence of the judgment, and drops the paused report: "
        f"{every} {judged.drops}",
        len(every) == 4
        and every[0] == "the bench stopped with the status 3"
        and "no pin" in every[1]
        and "other processes used 50.0 %" in every[2]
        and "the cores lost 40 ms to steal (cpu224 40 ms)" in every[3]
        and judged.drops == {"push": bench_record.DROP_PAUSE}
        and "2.40 ms to a pause" in judged.skip_reasons(paused)[-1],
    )
    read = report(steal_cores=2)
    unseen = bench_record.judgment_of(0, (read,), {224: 10.0}, 2.0)
    unseen_note = "the cores lost 10 ms to steal (cpu224 10 ms) outside the sampled loops of the reports, so no sample"
    expect(
        f"steal of a run whose reports read their own steal, and that no report saw, is a note: {unseen}",
        unseen.reasons == () and unseen.drops == {} and unseen.notes == (f"{unseen_note} holds it",),
    )
    seen = bench_record.judgment_of(0, (report(steal_cores=2, steal_ticks=1, stolen_cores=1), read), {224: 10.0}, 2.0)
    expect(
        f"a report whose sampled loop saw a tick is dropped, and the steal of the run is no note then: {seen}",
        seen.reasons == () and seen.drops == {"push": bench_record.DROP_STEAL} and seen.notes == (),
    )
    parked = bench_record.judgment_of(0, (report(steal_cores=1, parked_threads=2),), {224: 0.0}, 2.0)
    expect(
        f"a report whose other threads park gives a note that only the ticks judge their cores: {parked.notes}",
        parked.reasons == ()
        and parked.notes
        == ("the report push has 2 threads that park, so only the steal ticks of 10 ms judge their cores",),
    )
    both = bench_record.judgment_of(0, (report(steal_ticks=1, steal_cores=1, stolen_cores=1, paused=1),), None, 2.0)
    expect("a report with steal and a pause is dropped for the steal", both.drops == {"push": bench_record.DROP_STEAL})
    clock = bench_record.SOURCE_CLOCK
    quiet_clock = bench_record.judgment_of(0, None, {224: 0.05}, 2.0, steal_source=clock)
    stolen_clock = bench_record.judgment_of(0, None, {224: 0.15, 226: 0.02}, 2.0, steal_source=clock)
    stolen_reason = (
        "the cores lost 0.150 ms to steal by the steal clock (cpu224 0.150 ms): the hypervisor ran other work on "
        "their host cores"
    )
    expect(
        "a run with no report is valid when the steal clock of each core stayed at most 0.1 ms, and it gives a reason "
        f"for a core over it: {stolen_clock.reasons}",
        quiet_clock.reasons == () and stolen_clock.reasons == (stolen_reason,),
    )
    clocked = report(
        steal_cores=1, steal_ticks=2, steal_source=clock, stolen=1, clock_steal_cores=1, clock_steal_max_ns=150_000
    )
    by_clock = bench_record.judgment_of(0, (clocked,), {224: 0.15}, 2.0, steal_source=clock)
    expect(
        f"a report stolen by the steal clock is dropped, and its line names the clock: {by_clock.skip_reasons((clocked,))}",
        by_clock.drops == {"push": bench_record.DROP_STEAL}
        and "one core lost 150 us of steal in its sampled loop by the steal clock, against a bound of 100 us"
        in by_clock.skip_reasons((clocked,))[-1],
    )
    ticked = report(steal_cores=1, steal_ticks=2, steal_source=clock, stolen=0, clock_steal_max_ns=50_000)
    ticks_only = bench_record.judgment_of(0, (ticked,), {224: 0.05}, 2.0, steal_source=clock)
    expect(
        f"a report whose ticks grew and whose steal clock stayed under the bound is not dropped: {ticks_only.drops}",
        ticks_only.drops == {} and ticks_only.reasons == (),
    )
    parked_clock = bench_record.judgment_of(
        0, (report(steal_cores=1, parked_threads=2, steal_source=clock),), {224: 0.0}, 2.0, steal_source=clock
    )
    parked_windows = bench_record.judgment_of(
        0,
        (
            report(
                steal_cores=1, parked_threads=2, steal_source=clock, window_judged=1, window_count=5, clean_windows=5
            ),
        ),
        {224: 0.0},
        2.0,
        steal_source=clock,
    )
    expect(
        f"a report whose threads park and that no window judged is judged by the steal clock of its whole loop, and a "
        f"report whose windows the clock judged gives no such note: {parked_clock.notes}",
        parked_clock.notes
        == ("the report push has 2 threads that park, so only the steal clock of its whole loop judges their cores",)
        and parked_windows.notes == (),
    )
    expect(
        "a run past its time limit, a tail that does not read and a host with no busy time each give their reason",
        bench_record.judgment_of(None, "the tail does not read", None, None).reasons
        == ("the bench ran for more time than its limit", "the tail does not read", "the host gave no busy time"),
    )
    fenced = bench_record.judgment_of(0, paused, {224: 40.0}, 50.0, is_fenced=True)
    quiet_fenced = bench_record.judgment_of(0, clean, {224: 0.0}, 50.0, is_fenced=True)
    expect(
        f"on fenced cores a busy host is a note and not a reason, steal stays a reason, and a pause a drop: {fenced}",
        len(fenced.reasons) == 1
        and "steal" in fenced.reasons[0]
        and fenced.drops == {"push": bench_record.DROP_PAUSE}
        and fenced.notes
        == ("other processes used 50.0 % of the host, more than 10 %, outside the fenced cores of the run",)
        and quiet_fenced.reasons == ()
        and len(quiet_fenced.notes) == 1,
    )
    missed = report(indirect_branches=1000, indirect_misses=667, mispredicted_calls=1)
    marked = bench_record.judgment_of(0, (missed,), {224: 0.0}, 2.0)
    unmarked = bench_record.judgment_of(0, (report(indirect_branches=1000, indirect_misses=5),), {224: 0.0}, 2.0)
    expect(
        f"a report with mispredicted calls gives a note and stays valid, and one under the bound gives none: {marked}",
        marked.reasons == ()
        and marked.drops == {}
        and marked.notes
        == (
            (
                "the processor mispredicted 66.7 % of the indirect branches of the report push, so its time holds the "
                "branch predictor"
            ),
        )
        and unmarked == bench_record.Judgment(()),
    )
    control = {"control_readings": 41, "window_count": 40, "core_ghz": 2.2, "slowest_chain": 1.0}
    slow = report(**control, slow_windows=12, slow_samples=300, slowest_wide=1.77)
    marked = bench_record.judgment_of(0, (slow,), {224: 0.0}, 2.0)
    unmarked = bench_record.judgment_of(0, (report(**control, slowest_wide=1.02),), {224: 0.0}, 2.0)
    expect(
        f"a report whose control was slow beside some windows gives a note, and one with no such window none: {marked}",
        marked.reasons == ()
        and marked.drops == {}
        and len(marked.notes) == 1
        and "slow at 12 of 40 windows, which hold 300 of its" in marked.notes[0]
        and "up to 1.77 times" in marked.notes[0]
        and unmarked == bench_record.Judgment(()),
    )
    beside = report(**control, slow_memory_windows=9, slow_memory_samples=200, memory_ns=110, slowest_memory=4.6)
    marked = bench_record.judgment_of(0, (beside,), {224: 0.0}, 2.0)
    expect(
        f"a report with slow memory beside some windows gives a note of its own and stays valid: {marked}",
        marked.reasons == ()
        and marked.drops == {}
        and len(marked.notes) == 1
        and "slow at 9 of 40 windows, which hold 200 of its" in marked.notes[0]
        and "up to 4.6 times" in marked.notes[0],
    )
    window_cases(expect)


def window_cases(expect: testing.Expect) -> None:
    """Hold the judgment of a report that the windows judged: it drops only for too few clean windows, a steal or a
    pause of its loop is a note, and a row of record takes the percentiles of its clean windows."""
    windowed = {"window_judged": 1, "window_count": 54, "window_ns": 2_000_000, "steal_cores": 2}
    kept = report(**windowed, clean_windows=40, steal_ticks=3, stolen_cores=1, paused=1, clean_p50=9.0, clean_p99=11.0)
    judged = bench_record.judgment_of(0, (kept,), {224: 30.0}, 2.0)
    expect(
        f"a judged report with 40 clean windows stays despite the steal and the pause of its loop, and a note names "
        f"it: {judged}",
        judged.reasons == ()
        and judged.drops == {}
        and judged.notes
        == (
            (
                "the report push saw 3 ticks of steal or a pause in its sampled loop, and its windows placed each "
                "loss: 40 of 54 windows were clean"
            ),
        ),
    )
    refused = report(**windowed, clean_windows=19, steal_ticks=12, stolen_cores=1)
    dropped = bench_record.judgment_of(0, (refused,), {224: 120.0}, 2.0)
    expect(
        f"a judged report of a loop that lost 41 % of its time keeps 19 clean windows, fewer than 32, and is dropped "
        f"for its windows: {dropped.skip_reasons((refused,))}",
        dropped.drops == {"push": bench_record.DROP_WINDOWS}
        and dropped.skip_reasons((refused,))
        == (
            (
                "the report push is dropped: 19 of 54 windows of 2.00 ms were clean, fewer than 32: a judged thread "
                "lost more than 100 us in each other window"
            ),
        ),
    )
    short = {"window_judged": 1, "window_count": 5, "clean_windows_needed": 5, "window_ns": 2_000_000}
    whole = bench_record.judgment_of(0, (report(**short, clean_windows=5),), {224: 0.0}, 2.0)
    broken = bench_record.judgment_of(0, (report(**short, clean_windows=4),), {224: 0.0}, 2.0)
    expect(
        f"a judged report of a short loop of 5 windows needs each of its 5 windows clean: {broken.drops}",
        whole.drops == {} and broken.drops == {"push": bench_record.DROP_WINDOWS},
    )
    copy = bench_record.report_fields(kept)
    plain = bench_record.report_fields(report())
    expect(
        "a row of record takes the p50 and the p99 of the clean windows of a judged copy, and of all the samples of "
        "each other copy",
        bench_record.copy_number(copy, "p50") == 9.0
        and bench_record.copy_number(copy, "p99") == 11.0
        and bench_record.copy_number(plain, "p50") == 10.0,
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
        dropped = replace(record_of("20261211T140204-bench_a-3fab"), drops={"push": bench_record.DROP_PAUSE})
        bench_record.written(dropped, folder)
        read_dropped = bench_record.read_record(dropped.run, folder)
        expect(
            "a record with a drop reads back with it, and it is usable and not valid",
            read_dropped == dropped and read_dropped.is_usable and not read_dropped.is_valid,
        )
        named = replace(
            record_of("20261211T140205-command-3fac"), target="command", words=("python3", "-V"), reports=()
        )
        bench_record.written(named, folder)
        expect(
            "the record of a command reads back with its words",
            bench_record.read_record(named.run, folder) == named,
        )
        quiet = record_of("20261211T140206-bench_a-3fad")
        verdicts = [
            quiet.verdict(),
            record.verdict(),
            dropped.verdict(),
            named.verdict(),
            replace(quiet, reports=()).verdict(),
            *(replace(quiet, reports=(), target=writer).verdict() for writer in sorted(bench_record.PROFILE_WRITERS)),
        ]
        silent = "no report of the harness, so no number of this run is of record"
        expect(
            f"only a usable run with a report, or of a bench that writes the profile, reads as valid: {verdicts}",
            verdicts
            == ["valid", "NOT VALID: a reason", "usable, with the reports push dropped", silent, silent]
            + ["valid"] * len(bench_record.PROFILE_WRITERS),
        )
        earlier = folder / "earlier.json"
        old_form = {key: value for key, value in json.loads(path.read_text(encoding="utf-8")).items() if key != "drops"}
        earlier.write_text(json.dumps(old_form), encoding="utf-8")
        expect(
            "a record written before the drops reads with no drop",
            bench_record.read_record(str(earlier)).drops == {},
        )
        ordered = replace(record_of("20261211T140205-bench_a-3fac"), cores=(224, 226), order=(226, 224))
        bench_record.written(ordered, folder)
        old_order = {
            key: value for key, value in json.loads(path.read_text(encoding="utf-8")).items() if key != "order"
        }
        earlier.write_text(json.dumps(old_order), encoding="utf-8")
        expect(
            "a record holds the order of its cores, slot 0 first, and a record written before the order reads with none",
            bench_record.read_record(ordered.run, folder) == ordered
            and bench_record.read_record(str(earlier)).order == (),
        )
        earlier.unlink()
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
            f"a run writes its record with the exit, the reports, the reason of no pin and the drop of the pause, and "
            f"prints the text before the JSON tail only: {found.reasons} {found.drops}",
            read == found
            and found.exit == 0
            and [item["name"] for item in found.reports] == ["push"]
            and any("no pin" in reason for reason in found.reasons)
            and found.drops == {"push": bench_record.DROP_PAUSE}
            and "3.00 ms to a pause" in found.drop_lines()[0]
            and found.program_sha256 == bench_record.program_hash(program)
            and "a line of the bench" in printed
            and bench_reader.MARKER not in printed
            and f"the run is recorded as {found.run} (NOT VALID" in printed,
        )
        expect(
            "a record with no reason and no drop is valid",
            replace(found, reasons=(), drops={}).is_valid and not replace(found, reasons=()).is_valid,
        )


def round_of(
    name: str,
    p50: float,
    drops: dict[str, str] | None = None,
    exit_status: int | None = 0,
    reasons: tuple[str, ...] = (),
) -> bench_record.RunRecord:
    """Return a planted record of one round with the reports push and pop, the clean copies of a bare-metal host."""
    reports = tuple(
        {**REPORT, "name": label, "p50": p50 + offset, "p99": p50 * 2, "max": p50 * 3, "steal_cores": 2}
        for label, offset in (("push", 0.0), ("pop", 1.0))
    )
    return replace(record_of(name, reasons), reports=reports, drops=drops or {}, exit=exit_status)


def rounds_cases(expect: testing.Expect) -> None:
    """Hold the rounds: the stop at the clean copies, at the limit and at a final round, the record and the verdict."""
    planted = iter(
        [
            round_of("r1", 10.0),
            round_of("r2", 12.0, {"pop": bench_record.DROP_STEAL}),
            round_of("r3", 11.0, reasons=("other processes used 50.0 % of the host, more than 10 %",)),
            round_of("r4", 13.0),
            round_of("r5", 9.0, {"push": bench_record.DROP_PAUSE}),
            round_of("r6", 14.0),
        ]
    )
    said: list[str] = []
    records = bench_record.run_rounds(lambda: next(planted), 3, said.append)
    record = bench_record.rounds_record(records, 3, "bench_a", 1794835123.0)
    rows = {row.name: row for row in record.rows}
    expect(
        f"the rounds stop when each report has its clean copies, and each drop and each round that does not count is "
        f"said: {[item.run for item in records]} {said}",
        [item.run for item in records] == ["r1", "r2", "r3", "r4", "r5"]
        and any("the round r3 does not count" in line for line in said)
        and any("in the round r2, the report pop is dropped: its cores lost 0 ticks" in line for line in said)
        and any("in the round r5, the report push is dropped: the measuring thread lost" in line for line in said),
    )
    expect(
        f"each report has its copies, the rounds that it needed and its drops by kind: {rows}",
        (rows["push"].copies, rows["push"].rounds, rows["push"].drops) == (3, 4, {"pause": 1, "round": 1})
        and (rows["pop"].copies, rows["pop"].rounds, rows["pop"].drops) == (3, 5, {"round": 1, "steal": 1}),
    )
    expect(
        f"a report gives the median of its p50 with its quartiles, the median of its p99 and its largest max: "
        f"{rows['push']}",
        (rows["push"].p50, rows["push"].p50_q1, rows["push"].p50_q3) == (12.0, 11.0, 12.5)
        and rows["push"].p99 == 24.0
        and rows["push"].max == 39.0,
    )
    status, lines = bench_record.rounds_lines(record)
    expect(f"rounds whose reports have their copies give the verdict of each report: {lines}", status == 0)

    short = iter([round_of(f"s{count}", 10.0, {"pop": bench_record.DROP_STEAL}) for count in range(1, 20)])
    records = bench_record.run_rounds(lambda: next(short), 2, said.append)
    status, lines = bench_record.rounds_lines(bench_record.rounds_record(records, 2, "bench_a", 1794835123.0))
    expect(
        f"rounds stop when a report cannot reach its copies in the rounds that are left, one round before their "
        f"limit here, and the refusal names that report: {len(records)} {lines[0]} {said[-1]}",
        len(records) == 2 * bench_record.ROUND_FACTOR - 2 + 1
        and status == 1
        and lines[0]
        == "loop bench: REFUSED, 1 of 2 reports fell short after 5 rounds of at most 6: pop (0 of 2 clean copies, "
        "dropped: steal 5)"
        and said[-1]
        == "loop bench: the rounds stop at s5: the reports pop cannot reach 2 clean copies, with 1 round left",
    )
    late = iter(
        [round_of(f"t{count}", 10.0, {"pop": bench_record.DROP_STEAL} if count <= 3 else None) for count in range(1, 9)]
    )
    records = bench_record.run_rounds(lambda: next(late), 2, said.append)
    expect(
        f"a report that can still reach its copies keeps the rounds going: {[item.run for item in records]}",
        [item.run for item in records] == ["t1", "t2", "t3", "t4", "t5"],
    )
    stuck = iter([round_of(f"u{count}", 10.0, {"pop": bench_record.DROP_STEAL}) for count in range(1, 20)])
    records = bench_record.run_rounds(lambda: next(stuck), bench_record.ROUNDS, said.append)
    expect(
        f"with the copies of record, a report dropped in each round stops the rounds after "
        f"{bench_record.ROUNDS * bench_record.ROUND_FACTOR - bench_record.ROUNDS + 1} of at most "
        f"{bench_record.ROUNDS * bench_record.ROUND_FACTOR}: {len(records)}",
        len(records) == bench_record.ROUNDS * bench_record.ROUND_FACTOR - bench_record.ROUNDS + 1,
    )
    final = iter([round_of("f1", 10.0, exit_status=3), round_of("f2", 10.0)])
    records = bench_record.run_rounds(lambda: next(final), 2, said.append)
    expect(
        "the rounds stop at a round with an exit other than 0",
        [item.run for item in records] == ["f1"] and "the rounds stop at f1" in said[-1],
    )
    silent = replace(round_of("n1", 10.0), reports=())
    records = bench_record.run_rounds(lambda: silent, 2, said.append)
    status, lines = bench_record.rounds_lines(bench_record.rounds_record(records, 2, "bench_a", 1794835123.0))
    expect(
        f"a bench with no report stops after one round, and the verdict refuses it, because no number of it is of "
        f"record: {len(records)} {lines}",
        len(records) == 1
        and status == 1
        and len(lines) == 1
        and lines[0].startswith("loop bench: REFUSED, the rounds of bench_a gave no report of the harness"),
    )
    for writer in sorted(bench_record.PROFILE_WRITERS):
        status, lines = bench_record.rounds_lines(bench_record.rounds_record(records, 2, writer, 1794835123.0))
        expect(
            f"a bench that writes the host profile gives no report and no refusal: {lines}",
            status == 0 and lines == [f"loop bench: {writer} writes the host profile, and it gives no report"],
        )
    moved = (replace(round_of("m1", 10.0), order=(224, 226)), replace(round_of("m2", 10.0), order=(228, 226)))
    moved_record = bench_record.rounds_record(moved, 2, "bench_a", 1794835123.0)
    expect(
        f"a record of rounds holds the order of the cores of each round, in the order of its runs: "
        f"{moved_record.orders}",
        moved_record.runs == ("m1", "m2") and moved_record.orders == ((224, 226), (228, 226)),
    )
    with tempfile.TemporaryDirectory(prefix="bench-rounds-") as work_text:
        path = bench_record.written_rounds(record, Path(work_text))
        moved_path = bench_record.written_rounds(moved_record, Path(work_text))
        before_orders = Path(work_text, "before-orders.json")
        old_form = json.loads(moved_path.read_text(encoding="utf-8"))
        del old_form["orders"]
        before_orders.write_text(json.dumps(old_form), encoding="utf-8")
        expect(
            "a record of rounds reads back from its path as it was written, with the order of each round, and a "
            "record written before the orders reads with none",
            bench_record.read_rounds(str(path)) == record
            and bench_record.read_rounds(str(moved_path)) == moved_record
            and bench_record.read_rounds(str(before_orders)).orders == (),
        )


# The verdict of five rounds on a bare-metal host: each core reads its steal, no tick and no pause, so each round is
# clean, the rounds end at the fifth, and the only note is the resolution of the judgment.
BARE_METAL_LINES = [
    "loop bench: each of the 2 reports has 5 clean copies after 5 rounds",
    "loop bench: push: p50 10.2 ns (q1 10.1, q3 10.3), p99 20.4 ns, max 31.2 ns, 5 clean copies, 5 rounds needed",
    "loop bench: pop: p50 11.2 ns (q1 11.1, q3 11.3), p99 20.4 ns, max 31.2 ns, 5 clean copies, 5 rounds needed",
    (
        "loop bench: note: the steal column of /proc/stat counts in ticks of 10 ms, so a sampled loop that lost less "
        "than one tick to steal reads as clean.  The pause check judges the measuring thread at 1 ms, and each "
        "spinning thread at the larger of 1 ms and 0.1 % of its window.  A report whose threads each spun is judged "
        "by each window, and it needs 32 windows in which each thread lost at most 100 us"
    ),
]


def bare_metal_cases(expect: testing.Expect) -> None:
    """Hold the golden verdict of the rounds of a bare-metal host, which judges each round by the same rules."""
    planted = iter(
        round_of(f"b{count}", p50) for count, p50 in enumerate((10.0, 10.1, 10.2, 10.3, 10.4, 10.5), start=1)
    )
    records = bench_record.run_rounds(lambda: next(planted), bench_record.ROUNDS, print)
    status, lines = bench_record.rounds_lines(
        bench_record.rounds_record(records, bench_record.ROUNDS, "bench_a", 1794835123.0)
    )
    expect(
        f"the rounds of a bare-metal host end at {bench_record.ROUNDS} rounds with the golden verdict: {lines}",
        len(records) == bench_record.ROUNDS and status == 0 and lines == BARE_METAL_LINES,
    )


def main(argv: list[str]) -> int:
    """Run each case, and return 0 when each case holds."""
    return testing.run(
        __name__.removeprefix("assay."),
        argv,
        (judgment_cases, record_cases, run_cases, rounds_cases, bare_metal_cases),
    )

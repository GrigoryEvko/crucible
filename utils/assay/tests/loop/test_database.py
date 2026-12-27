"""The test of the database of the landing gate (assay.loop.database), on planted rounds and planted jobs.

`guard selftest tests.loop.test_database` runs the test.  Each case writes one line.  Exit 0 when each case holds, else 1.
"""

import sqlite3
import tempfile
import threading
from dataclasses import replace
from pathlib import Path
from typing import Any
from unittest import mock

from assay.core import testing
from assay.loop import database, machine, memory_use

COMMIT = "c" * 40
JOB = database.Job(database.TEST, "test_a", "near", 1.2344, "run", 2.5, 2048)
PEAK = {"second": 2.0, "process_gb": 30.5}
MEMORY = {**dict.fromkeys(database.MEMORY_COLUMNS, 1), "limit_gb": 170.0, "peak": PEAK}
USE = {**dict.fromkeys(database.HOST_COLUMNS, 5), "misplaced_s": 7.5}


def record_of(run: int, *, landed: bool = True, **fields: Any) -> dict[str, Any]:
    """Return a record of a round with the fields that each round has."""
    return {
        "time": "2026-12-26T20:00:00Z",
        "mode": "land",
        "base": False,
        "head": "a" * 40,
        "commit": "b" * 40,
        "final": COMMIT,
        "landed": landed,
        "seconds": 3.5,
        "logs": f"/work/logs/run-{run:06d}" if run else "",
        **fields,
    }


def rows_of(work: Path, query: str) -> list[tuple[Any, ...]]:
    """Return the rows of a query."""
    with database.opened(work) as connection:
        return list(connection.execute(query))


def refusal_of(work: Path, is_writer: bool = False) -> str:
    """Return the text of the error of an open and a read, or "" with no error."""
    try:
        with database.opened(work, is_writer) as connection:
            connection.execute("SELECT count(*) FROM rounds").fetchone()
    except database.DatabaseError as problem:
        return str(problem)
    return ""


def round_cases(expect: testing.Expect, work: Path) -> None:
    """Hold each part of a round in its table, and a round with only the fields that each record has."""
    record = record_of(
        12,
        lane=2,
        round_kind="full",
        cpu_seconds=99.5,
        left_out=3,
        requests=[
            {"number": 7, "queued": "2026-12-26T19:00:00Z", "subject": "Add a row", "result": "landed"},
            {"number": 8, "subject": "Add no row", "result": "refused"},
        ],
        configurations=("default", "tsan"),
        step_seconds=(2.0, 3.0),
        slot_seconds=(8.0, 9.0),
        step_times=(("prepare", 0.5), ("default.test", 2.0)),
        focus=({"configuration": "tsan", "names": ("test_b", "test_c")},),
        problems=("tsan: red",),
        flaky=("default: test_a", "tsan: test_b"),
        memory=MEMORY,
        host_use=USE,
    )
    database.add_rounds(work, [record, record_of(0, landed=False)])
    expect(
        "a round gives its run, its commit, its lane, its kind and its times, and the defaults for a field with none",
        rows_of(work, "SELECT run, final, lane, landed, round_kind, seconds, cpu_seconds, left_out FROM rounds")
        == [(12, COMMIT, 2, 1, "full", 3.5, 99.5, 3), (0, COMMIT, 1, 0, "", 3.5, 0.0, 0)],
    )
    expect(
        "each request keeps its place, and a request with no entry time has an empty one",
        rows_of(work, "SELECT round, position, number, queued, subject, result FROM requests")
        == [(1, 0, 7, "2026-12-26T19:00:00Z", "Add a row", "landed"), (1, 1, 8, "", "Add no row", "refused")],
    )
    expect(
        "a configuration gets its times, and no value for a time that the record does not hold",
        rows_of(work, "SELECT name, seconds, slot_seconds, wait_seconds FROM configurations")
        == [("default", 2.0, 8.0, None), ("tsan", 3.0, 9.0, None)],
    )
    expect(
        "the steps, the notes and the focus keep their sequence",
        rows_of(work, "SELECT name, seconds FROM steps") == [("prepare", 0.5), ("default.test", 2.0)]
        and rows_of(work, "SELECT kind, text FROM notes ORDER BY kind, position")
        == [("flaky", "default: test_a"), ("flaky", "tsan: test_b"), ("problems", "tsan: red")]
        and rows_of(work, "SELECT configuration, name FROM focus") == [("tsan", "test_b"), ("tsan", "test_c")],
    )
    expect(
        "the use of the memory and of the hosts has one row for the round that measured it",
        rows_of(work, "SELECT round, limit_gb, peak_second, peak_process_gb FROM memory_use") == [(1, 170.0, 2.0, 30.5)]
        and rows_of(work, "SELECT round, misplaced_s FROM host_use") == [(1, 7.5)],
    )


def job_cases(expect: testing.Expect, work: Path) -> None:
    """Hold the jobs of a run beside the commit of its round, a second attempt, and a job with no cost."""
    logs = work / "logs" / "run-000003"
    database.add_jobs(logs, "default", [JOB, database.Job(database.TEST, "test_b", "far", 0.5, "fail")])
    query = "SELECT commit_id, configuration, name, host, seconds, cpu_seconds, peak_mb, result FROM job_times"
    expect(
        "the jobs of a run stand in the database before its round, with whole milliseconds and no commit",
        sorted(rows_of(work, query), key=lambda row: str(row[2]))
        == [
            (None, "default", "test_a", "near", 1.234, 2.5, 2.0, "run"),
            (None, "default", "test_b", "far", 0.5, None, None, "fail"),
        ],
    )
    database.add_jobs(logs, "default", [replace(JOB, attempt=1)])
    database.add_jobs(logs, "tsan", [JOB])
    database.add_rounds(work, [record_of(3)])
    expect(
        "a second attempt and a second configuration are rows of their own, and each job has the commit of its round",
        rows_of(work, "SELECT configuration, attempt FROM job_times WHERE name = 'test_a' ORDER BY 1, 2")
        == [("default", 0), ("default", 1), ("tsan", 0)]
        and rows_of(work, "SELECT DISTINCT commit_id FROM job_times") == [(COMMIT,)],
    )
    expect(
        "the folder of a run gives its number and its work directory, and the folder of all logs is the run 0",
        database.place_of(Path("/work/logs/run-005508")) == (Path("/work"), 5508)
        and database.place_of(Path("/work/logs")) == (Path("/work"), 0),
    )
    database.add_kill(logs, "2026-12-26T20:00:01Z", "tsan", 1.2, "tsan: test_b")
    expect(
        "a kill for lack of memory names its run, its configuration and the memory of a job",
        rows_of(work, "SELECT run, configuration, gb_per_job, problem FROM kills")
        == [(3, "tsan", 1.2, "tsan: test_b")],
    )


def cost_cases(expect: testing.Expect, work: Path) -> None:
    """Hold the cost of the last whole run of each job, and the end of the cost of a job that does not run any more."""
    unit = database.Job(database.COMPILE, "a.o", "far", 3.0, "exit 0", 2.5, 1000)
    refused = database.Job(database.FIXTURE, "neg.o", "near", 1.0, "exit 1", 0.5, 300)
    broken = [
        replace(job, result=result, cpu_seconds=0.1, peak_kb=1)
        for job, result in ((JOB, "fail"), (unit, "exit 1"), (refused, "exit -15"))
    ]
    unmeasured = database.Job(database.TEST, "test_b", "near", 1.0, "run")
    database.add_jobs(work / "logs" / "run-000001", "default", [JOB, unit, refused, unmeasured])
    database.add_jobs(work / "logs" / "run-000002", "default", broken)
    compiles = {("default", "a.o"): database.Cost(3.0, 2.5, 1000), ("default", "neg.o"): database.Cost(1.0, 0.5, 300)}
    found = database.job_costs(work, database.COMPILE, database.FIXTURE)
    expect(f"a run with an error or a signal does not change the cost of a job: {found}", found == compiles)
    found = database.job_costs(work, database.TEST)
    expect(
        f"a test gives its cost, and a job with no measure gives none: {found}",
        found == {("default", "test_a"): database.Cost(1.234, 2.5, 2048)},
    )
    later = [replace(unit, seconds=4.0), replace(unit, peak_kb=7, attempt=1)]
    database.add_jobs(work / "logs" / "run-000003", "default", later)
    found = database.job_costs(work, database.COMPILE)
    expect(
        f"a later run replaces the cost, and so does a second attempt: {found}",
        found == {("default", "a.o"): database.Cost(3.0, 2.5, 7)},
    )
    database.add_rounds(work, [record_of(2 + database.KEPT_COST_RUNS)])
    expect(
        "the cost of a job that did not run for a long time goes",
        rows_of(work, "SELECT run, count(*) FROM costs GROUP BY run") == [(3, 1)],
    )


def moved_cases(expect: testing.Expect, work: Path) -> None:
    """Hold the host that a run gives to some of its tests after their rows are written."""
    for run in (1, 2):
        logs = work / "logs" / f"run-{run:06d}"
        database.add_jobs(logs, "default", [JOB, replace(JOB, attempt=1), replace(JOB, name="test_b")])
        database.add_jobs(logs, "tsan", [JOB])
    database.move_tests(work / "logs" / "run-000002", "default", [("test_a", 1), ("no_test", 0)], "far")
    query = "SELECT run, configuration, name, attempt FROM job_times WHERE host = 'far'"
    found = rows_of(work, query)
    is_right = found == [(2, "default", "test_a", 1)]
    expect(f"only the named attempt of the run and of the configuration moves: {found}", is_right)


def machine_cases(expect: testing.Expect, work: Path) -> None:
    """Hold the facts of the hosts of a run, a host with a new kernel, and a file that lacks the tables of the facts."""
    near = replace(machine.read_machine(), host="near", kernel="1.0")
    newer = replace(near, kernel="2.0")
    far = replace(near, host="far")
    database.add_jobs(work / "logs" / "run-000001", "default", [JOB])
    with database.writing(work) as connection:
        connection.execute("DROP TABLE machines")
        connection.execute("DROP TABLE run_machines")
    for run, hosts in ((1, [near, far]), (2, [near, far]), (3, [newer])):
        database.add_machines(work / "logs" / f"run-{run:06d}", hosts)
    expect(
        "a file with no table of the facts gets it, and each set of facts has one row",
        rows_of(work, "SELECT host, kernel FROM machines ORDER BY id")
        == [("near", "1.0"), ("far", "1.0"), ("near", "2.0")],
    )
    query = (
        "SELECT run, names.name, kernel, threads FROM run_machines JOIN names ON names.id = run_machines.host "
        "JOIN machines ON machines.id = machine ORDER BY run, names.name"
    )
    count = near.threads
    expect(
        "each run gives the facts of its hosts, and an earlier run keeps the earlier kernel",
        rows_of(work, query)
        == [
            (1, "far", "1.0", count),
            (1, "near", "1.0", count),
            (2, "far", "1.0", count),
            (2, "near", "1.0", count),
            (3, "near", "2.0", count),
        ],
    )
    joined = "SELECT kernel FROM jobs JOIN run_machines USING (run, host) JOIN machines ON machines.id = machine"
    expect("a job finds the facts of its host", rows_of(work, joined) == [("1.0",)])


def limit_cases(expect: testing.Expect, work: Path) -> None:
    """Hold each measurement of an old run, and the state of the suite that goes at its limit."""
    newest = 100_000
    old = newest - database.KEPT_SUITE_RUNS
    runs = (1, old, old + 1)
    for run in runs:
        database.add_jobs(work / "logs" / f"run-{run:06d}", "default", [JOB])
    with database.writing(work) as connection:
        columns = ("run", *memory_use.COLUMNS)
        rows = [(run, *(0,) * len(memory_use.COLUMNS)) for run in runs]
        database.insert(connection, memory_use.TABLE, columns, rows)
        connection.executemany("INSERT INTO suite_rounds VALUES (?, 1)", [(run,) for run in runs])
    database.add_rounds(work, [record_of(1), record_of(old, landed=False), record_of(newest)])
    kept = [(run,) for run in runs]
    expect(
        "each run keeps its jobs and its memory samples, also an old run that did not land",
        rows_of(work, "SELECT run FROM jobs ORDER BY run") == kept
        and rows_of(work, "SELECT run FROM memory_samples ORDER BY run") == kept,
    )
    left = rows_of(work, "SELECT run FROM suite_rounds")
    expect(
        "a round removes the state of the suite at its limit, and keeps that of a later run",
        (old,) not in left and (old + 1,) in left,
    )


def writer_cases(expect: testing.Expect, work: Path) -> None:
    """Hold many writers at the same time on a new file, a block that raises, and a reader with no file."""
    absent = work / "absent"
    absent.mkdir()
    expect("a reader makes no file", bool(refusal_of(absent)) and not (absent / database.FILE_NAME).exists())
    threads = [
        threading.Thread(target=database.add_jobs, args=(work / "logs" / f"run-{run:06d}", "default", [JOB]))
        for run in range(1, 9)
    ]
    for thread in threads:
        thread.start()
    for thread in threads:
        thread.join()
    expect(
        "eight writers of a new file give the rows of the eight, and one row for the name",
        rows_of(work, "SELECT count(DISTINCT run) FROM jobs") == [(8,)]
        and rows_of(work, "SELECT count(*) FROM names WHERE name = 'test_a'") == [(1,)],
    )
    database._make(work / database.FILE_NAME)
    expect(
        "a process that makes the file after a different one keeps the rows, and leaves no file of its own",
        rows_of(work, "SELECT count(DISTINCT run) FROM jobs") == [(8,)]
        and not [item.name for item in work.iterdir() if item.name.startswith(f".{database.FILE_NAME}")],
    )
    try:
        with database.writing(work) as connection:
            connection.execute("DELETE FROM jobs")
            raise ValueError
    except ValueError:
        pass
    expect("a block that raises changes nothing", rows_of(work, "SELECT count(*) FROM jobs") == [(8,)])


def refused_write_of(work: Path, busy_s: float) -> str:
    """Return the text of the error of a write that waits at most `busy_s` for a different writer, or ""."""
    with mock.patch.object(database, "BUSY_S", busy_s):
        try:
            with database.writing(work) as connection:
                connection.execute("DELETE FROM names")
        except database.DatabaseError as problem:
            return str(problem)
    return ""


def error_cases(expect: testing.Expect, work: Path) -> None:
    """Hold a writer beside a different one, a full database, and a text with bytes that are not UTF-8."""
    logs = work / "logs" / "run-000001"
    database.add_jobs(logs, "default", [JOB])
    with database.writing(work):
        said = refused_write_of(work, 0.0)
    expect(
        f"a write holds the lock from its start, and a second one that waits too long gives a line: {said}",
        "locked" in said and "damaged" not in said and rows_of(work, "SELECT count(*) FROM jobs") == [(1,)],
    )
    try:
        with database.writing(work) as connection:
            connection.execute("ROLLBACK")
            raise sqlite3.OperationalError("the planted disk is full")
    except database.DatabaseError as problem:
        said = str(problem)
    expect(
        f"an error after which SQLite ended the transaction keeps its text, and not that of a second rollback: {said}",
        "the planted disk is full" in said,
    )
    subject = "Add r\udcff.txt"
    database.add_rounds(work, [record_of(2, problems=(subject,))])
    expect(
        "a byte of a name that is not UTF-8 stands as its escape",
        rows_of(work, "SELECT text FROM notes") == [("Add r\\udcff.txt",)],
    )
    expect("the newest run is that of a round or of a job", database.newest_run(work) == 2)
    database.add_jobs(work / "logs" / "run-000009", "default", [JOB])
    expect("a run with no round counts too", database.newest_run(work) == 9)
    expect("with no database there is no run", database.newest_run(work / "absent") == 0)


def aside_cases(expect: testing.Expect, work: Path) -> None:
    """Hold the damaged pages, the files beside a damaged file, a file that is in use, and an empty file."""
    path = work / database.FILE_NAME
    sides = [Path(f"{path}{suffix}") for suffix in database.SIDE_SUFFIXES]

    def named() -> list[str]:
        """Return the names of the files that stand aside, with no time."""
        found = (item.name.partition(database.DAMAGED_SUFFIX) for item in work.iterdir())
        return sorted(rest.lstrip("-0123456789") for _, mark, rest in found if mark)

    path.touch()
    said = refusal_of(work, is_writer=True)
    expect(f"an empty file counts as damaged and goes aside: {said}", "is damaged" in said and not path.exists())
    database.add_jobs(work / "logs" / "run-000001", "default", [JOB])
    expect("the next writer starts a database there", rows_of(work, "SELECT count(*) FROM jobs") == [(1,)])
    page = 4096
    with open(path, "r+b") as handle:
        handle.seek(page)
        handle.write(b"\xff" * (path.stat().st_size - page))
    with database.opened(work):
        said = refusal_of(work)
        is_kept = path.exists()
    for side in sides:
        side.write_bytes(b"")
    expect(
        f"a file with damaged pages keeps its name while a process has it open: {said}",
        "is damaged" in said and is_kept,
    )
    said = refusal_of(work)
    expect(
        f"it goes aside when no process has it open, and no log stays beside the name: {said}, {named()}",
        "is damaged" in said and not any(item.exists() for item in (path, *sides)),
    )
    database.add_jobs(work / "logs" / "run-000002", "default", [JOB])
    damaged = next(item for item in work.iterdir() if item.name.partition(database.DAMAGED_SUFFIX)[1])
    database._set_aside(path, damaged.stat().st_ino)
    expect("a later finder of the old file keeps the new one", rows_of(work, "SELECT run FROM jobs") == [(2,)])


def damage_cases(expect: testing.Expect, work: Path) -> None:
    """Hold a file that is no database, a file of a different version, and a statement with an error."""
    path = work / database.FILE_NAME
    path.write_bytes(b"no database\n" * 100)
    said = refusal_of(work)
    kept = [item for item in work.iterdir() if database.DAMAGED_SUFFIX in item.name]
    expect(
        f"a file that is no database gets a different name, and its bytes stay: {said}",
        "is damaged" in said and not path.exists() and [item.read_bytes()[:11] for item in kept] == [b"no database"],
    )
    database.add_rounds(work, [record_of(1)])
    expect("the next writer starts an empty database", rows_of(work, "SELECT run FROM rounds") == [(1,)])
    try:
        rows_of(work, "SELECT no_column FROM rounds")
        said = ""
    except database.DatabaseError as problem:
        said = str(problem)
    expect(f"an error of a statement keeps the file: {said}", "no_column" in said and path.exists())
    with sqlite3.connect(path) as connection:
        connection.execute(f"PRAGMA user_version = {database.VERSION + 1}")
    connection.close()
    for is_writer in (False, True):
        said = refusal_of(work, is_writer)
        expect(
            f"a file of a different version is refused and stays: {said}", "has the version" in said and path.exists()
        )


def main(argv: list[str]) -> int:
    """Run each group of cases in a work directory of its own, and return 0 when each case holds."""

    def in_scratch(expect: testing.Expect) -> None:
        """Run the groups."""
        groups = (round_cases, job_cases, cost_cases, moved_cases, machine_cases, limit_cases, writer_cases)
        for group in (*groups, error_cases, aside_cases, damage_cases):
            with tempfile.TemporaryDirectory(prefix="test-database-") as scratch:
                group(expect, Path(scratch))

    return testing.run(__name__.removeprefix("assay."), argv, (in_scratch,))

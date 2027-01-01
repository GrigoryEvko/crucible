"""The test of the files with the times of each landed commit (assay.loop.metrics), in a throwaway repository.

`guard selftest tests.loop.test_metrics` runs the test.  Each case writes one line.  Exit 0 when each case holds, else 1.
"""

import contextlib
import functools
import sqlite3
import tempfile
from collections.abc import Callable, Sequence
from dataclasses import replace
from pathlib import Path
from typing import Any

from assay.core import git, testing
from assay.loop import database, machine, memory_use, metrics

NEAR, FAR, OLD = (
    replace(machine.read_machine(), host=name, kernel=kernel)
    for name, kernel in (("near", "1.0"), ("far", "1.0"), ("near", "0.9"))
)
MEMORY = {**dict.fromkeys(database.MEMORY_COLUMNS, 1), "limit_gb": 170.0}
# The columns whose values belong to one database: the numbers of the rounds and the runs, and the path of the logs.
OWN_COLUMNS = {"id", "round", "run", "logs"}


def job(name: str, host: str = "near", kind: str = database.TEST, attempt: int = 0) -> database.Job:
    """Return a job with a cost."""
    return database.Job(kind, name, host, 1.5, "run", 2.5, 2048, attempt)


def add_round(
    work: Path,
    root: Path,
    run: int,
    jobs: Sequence[database.Job] = (),
    hosts: Sequence[machine.Machine] = (NEAR, FAR),
    landed: bool = True,
    day: int = 26,
    head: str = "a" * 40,
    commit: str = "",
) -> str:
    """Write one round with a value of its run in each table, and return its commit, which the repository holds.

    With no `commit`, the round names a commit of its own that no branch holds.
    """
    commit = commit or git.added_commit(root, None, {"run.txt": f"{work} {run}\n".encode()}, f"Change {run}\n")
    logs = work / "logs" / f"run-{run:06d}"
    if jobs:
        database.add_jobs(logs, "default", jobs)
        database.add_machines(logs, hosts)
    record = {
        "time": f"2026-12-{day}T20:{run // 60:02d}:{run % 60:02d}Z",
        "mode": "land",
        "base": False,
        "head": head,
        "commit": "b" * 40,
        "final": commit,
        "landed": landed,
        "seconds": float(run),
        "logs": f"{Path.home()}/land/logs/run-{run:06d}",
        "requests": [{"number": run, "subject": f"Change {run}", "result": "landed"}],
        "configurations": ("default", "tsan"),
        "step_seconds": (run + 1.0, run + 2.0),
        "step_times": (("prepare", run / 2),),
        "focus": ({"configuration": "tsan", "names": (f"test_{run}",)},),
        "lowered": (f"a row of {Path.home()}/tree fell in {run}",),
        "memory": {**MEMORY, "peak": {"second": float(run), "process_gb": 30.5}},
        "host_use": {**dict.fromkeys(database.HOST_COLUMNS, 5), "misplaced_s": float(run)},
    }
    database.add_rounds(work, [record])
    return commit


def read(path: Path, query: str) -> list[tuple[Any, ...]]:
    """Return the rows of a query on a database file."""
    with contextlib.closing(sqlite3.connect(f"{path.as_uri()}?mode=ro", uri=True)) as connection:
        return list(connection.execute(query))


def rows_of(path: Path, commits: Sequence[str]) -> dict[str, list[tuple[Any, ...]]]:
    """Return each row of the rounds of some commits, by its table, with the texts in place of the numbers.

    Two databases that hold the same rounds then give one result, whatever numbers their names and machines have.
    """
    facts = ", ".join(f"machines.{name}" for name in database.FACT_TYPES)
    queries = {
        "jobs": "SELECT commit_id, configuration, kind, name, attempt, host, seconds, cpu_seconds, peak_mb, result "
        "FROM job_times",
        "machines": f"SELECT rounds.final, names.name, {facts} FROM run_machines JOIN rounds USING (run) "
        "JOIN names ON names.id = run_machines.host JOIN machines ON machines.id = run_machines.machine",
    }
    every = [row[0] for row in read(path, "SELECT name FROM sqlite_schema WHERE type = 'table'")]
    of_round = [name for name in every if read(path, f"PRAGMA table_info({name})")[0][1] == "round"]
    for table in ("rounds", *of_round):
        names = [row[1] for row in read(path, f"PRAGMA table_info({table})") if row[1] not in OWN_COLUMNS]
        columns = ", ".join(f"{table}.{name}" for name in names)
        source = "rounds" if table == "rounds" else f"{table} JOIN rounds ON rounds.id = {table}.round"
        queries[table] = f"SELECT rounds.final, {columns} FROM {source}"
    home = str(Path.home())
    return {
        table: sorted(
            (
                tuple(value.replace(home, "~") if isinstance(value, str) else value for value in row)
                for row in read(path, query)
                if row[0] in commits
            ),
            key=repr,
        )
        for table, query in queries.items()
    }


def files_of(work: Path, root: Path, revision: str = "HEAD") -> str:
    """Return a commit on a revision with the file of each landed round that the revision lacks, as a landing does."""
    commit = git.resolve(root, revision) or ""
    return git.replaced_commit(root, commit, metrics.missing_files(root, work, commit))


def refusal(action: Callable[[], object]) -> str:
    """Return the text of the error of an action, or "" with no error."""
    try:
        action()
    except (git.GitError, KeyError, sqlite3.Error, ValueError, database.DatabaseError) as problem:
        return str(problem)
    return ""


def changed_names(image: bytes | None) -> bytes:
    """Return a file with a different text for each of its names."""
    with metrics.database_of(image or b"") as part:
        part.execute("UPDATE names SET name = 'other ' || name")
        return part.serialize()


def file_cases(expect: testing.Expect, work: Path, root: Path) -> None:
    """Hold which rounds get a file, what the file holds, and a revision that has each file."""
    jobs = (
        job("test_a"),
        job("test_b", "far", database.COMPILE),
        job("test_a", attempt=1),
        replace(job("test_c"), cpu_seconds=None, peak_kb=None),
    )
    commit = add_round(work, root, 1, jobs)
    red_host = replace(NEAR, host="red-host")
    add_round(work, root, 2, (job("test_red", "red-host"),), (red_host,), landed=False)
    add_round(work, root, 3)
    with database.writing(work) as connection:
        columns = ("run", *memory_use.COLUMNS)
        rows = [(run, second, *(2,) * (len(memory_use.COLUMNS) - 1)) for run in (1, 2) for second in (1, 2)]
        database.insert(connection, memory_use.TABLE, columns, rows)
        connection.execute(
            "INSERT INTO kills (run, time, configuration, gb_per_job, problem) VALUES (1, 'now', 'tsan', 2.5, ?)",
            (f"{Path.home()}/tree lost a job",),
        )
    files = metrics.missing_files(root, work, "HEAD")
    expect(
        f"a red round and a round with no job get no file: {list(files)}",
        list(files) == [f"test/metrics/2026-12/26/2026-12-26T200001Z-{commit[:12]}.sqlite"],
    )
    image = next(iter(files.values()))
    strange = [text for text in (str(Path.home()), "test_red", "red-host") if text.encode() in image]
    expect(f"the file names no path of a home directory, and nothing of a different round: {strange}", not strange)
    expect("two calls give the same bytes", metrics.missing_files(root, work, "HEAD") == files)
    top = files_of(work, root)
    expect("a revision with each file lacks none", metrics.missing_files(root, work, top) == {})
    output = work / "all.sqlite"
    counts = metrics.join(root, top, output)
    wanted, found = rows_of(work / database.FILE_NAME, [commit]), rows_of(output, [commit])
    different = [table for table in wanted if wanted[table] != found[table] or not wanted[table]]
    expect(
        f"the join gives each row of the round in each table: {counts}, {different}",
        counts == (1, 4) and not different,
    )
    samples = read(output, "SELECT run, second, process_gb FROM memory_samples")
    kills = read(output, "SELECT run, configuration, gb_per_job, problem FROM kills")
    expect(f"the join gives the memory of each second: {samples}", samples == [(1, 1.0, 2.0), (1, 2.0, 2.0)])
    expect(
        f"the join gives the kills with no path of a person: {kills}", kills == [(1, "tsan", 2.5, "~/tree lost a job")]
    )


def join_cases(expect: testing.Expect, work: Path, root: Path) -> None:
    """Hold the joined database of two hosts, whose names, machines and runs have equal numbers with other meanings."""
    other = work / "other"
    other.mkdir()
    jobs = (job("test_a"), job("test_b", "far", database.COMPILE), job("test_a", attempt=1))
    ours = [add_round(work, root, run, jobs, hosts) for run, hosts in ((4, (OLD, FAR)), (5, (NEAR, FAR)))]
    theirs = [add_round(other, root, 4, (job("test_z", "far"), job("test_b"), job("test_a", "far")), (FAR, NEAR))]
    top = files_of(other, root, files_of(work, root))
    names = metrics.file_names(root, top)
    expect(f"the files of a second database stand beside the first ones: {names}", len(names) == 3)
    output = work / "all.sqlite"
    output.write_bytes(b"an earlier output")
    counts = metrics.join(root, top, output)
    expect(f"the join gives the counts of the rounds and the jobs: {counts}", counts == (3, 9))
    first, second = rows_of(work / database.FILE_NAME, ours), rows_of(other / database.FILE_NAME, theirs)
    joined = rows_of(output, [*ours, *theirs])
    wrong = [table for table in joined if joined[table] != sorted([*first[table], *second[table]], key=repr)]
    expect(f"each table holds each row of the two databases one time, with its texts: {wrong}", not wrong)
    kernels = read(output, "SELECT host, kernel FROM machines ORDER BY host, kernel")
    expect(
        f"equal facts of a host have one row: {kernels}",
        kernels == [("far", "1.0"), ("near", "0.9"), ("near", "1.0")],
    )


def commit_cases(expect: testing.Expect, work: Path, root: Path) -> None:
    """Hold the commit of a joined round whose file names a commit that the branch does not hold."""
    first = git.head(root)
    (root / "b.txt").write_text("b\n", encoding="utf-8")
    second = git.commit_all(root, "The second commit")
    # files_of() replaces the last commit, so the second one stays only below a third one.
    (root / "c.txt").write_text("c\n", encoding="utf-8")
    git.commit_all(root, "The third commit")
    jobs = (job("test_a"),)
    add_round(work, root, 1, jobs)
    add_round(work, root, 2, jobs, head=first, commit=second)
    third = add_round(work, root, 3, jobs, head=first)
    last = add_round(work, root, 4, jobs, head="c" * 40)
    output = work / "all.sqlite"
    metrics.join(root, files_of(work, root), output)
    found = [commit for (commit,) in read(output, "SELECT DISTINCT commit_id FROM job_times ORDER BY run")]
    expect(
        "a round takes the start of the next round for a commit that the branch lacks, a right commit stays, and a "
        f"round with no such start keeps its own: {[name[:8] for name in found]}",
        found == [first, second, third, last],
    )


def day_cases(expect: testing.Expect, work: Path, root: Path) -> None:
    """Hold the names of a day: one file for each name, a late file, a new day, and a database that starts again."""

    def held_names(revision: str) -> list[list[str]]:
        """Return the names of each file of a revision."""
        images = git.blobs(root, [f"{revision}:{name}" for name in metrics.file_names(root, revision)])
        return [sorted(metrics.names_of([image or b""])) for image in images]

    add_round(work, root, 2, (job("test_a"), job("test_b")))
    top = files_of(work, root)
    before = {name: git.show(root, top, name) for name in metrics.file_names(root, top)}
    add_round(work, root, 3, (job("test_b"), job("test_c")))
    add_round(work, root, 1, (job("test_c"), job("test_d")))
    add_round(work, root, 4, (job("test_a"),), day=27)
    top = files_of(work, root, top)
    found = held_names(top)
    first = ["default", "far", "near", "test_a", "test_b"]
    expect(
        f"a name stands one time in a day, also for a late file, and a new day names it again: {found}",
        found == [["test_c", "test_d"], first, [], ["default", "far", "near", "test_a"]],
    )
    expect("a later landing changes no file", all(git.show(root, top, name) == before[name] for name in before))
    (work / database.FILE_NAME).rename(work / "earlier.sqlite")
    add_round(work, root, 5, (job("test_e"), job("test_d")))
    top = files_of(work, root, top)
    output = work / "all.sqlite"
    metrics.join(root, top, output)
    rows = [name for (name,) in read(output, "SELECT name FROM job_times ORDER BY run, name")]
    wanted = ["test_c", "test_d", "test_a", "test_b", "test_b", "test_c", "test_d", "test_e", "test_a"]
    expect(f"the names stay right after the database of the gate starts again: {rows}", rows == wanted)


def bench_cases(expect: testing.Expect, work: Path, root: Path) -> None:
    """Hold which file carries a measurement of the benches, and its rows in the joined database."""

    def keep(suite: str, second: int, host: machine.Machine = NEAR) -> None:
        """Write one measurement that the host kept in a second of the minute of the rounds."""
        run = database.BenchRun(suite, f"start {second}", "d" * 40, "jemalloc 5", "8 cores")
        rows = [database.BenchRow("cell", kind, "us", second, 1.0, 99.0, 5) for kind in ("p50", "p99")]
        database.add_bench_run(work, run, host, rows, f"2026-12-26T20:00:{second:02d}Z")

    def without_benches(image: bytes | None) -> bytes:
        """Return a file as a tool with no such tables writes it."""
        with metrics.database_of(image or b"") as part:
            for table in metrics.BENCH_TABLES:
                part.execute(f"DROP TABLE {table}")
            return part.serialize()

    def suites_of(revision: str) -> list[list[str]]:
        """Return the suites of the measurements of each file of a revision."""
        found = []
        for (image,) in ([item] for day in metrics.day_images(root, revision) for item in day):
            with metrics.database_of(image) as part:
                has_table = metrics.has_table(part, "main", "bench_runs")
                query = "SELECT suite FROM bench_runs ORDER BY time"
                found.append([name for (name,) in part.execute(query)] if has_table else ["no table"])
        return found

    for run in (10, 20, 30):
        add_round(work, root, run, (job("test_a"),), (OLD, FAR))
    add_round(work, root, 25, (job("test_a"),), landed=False)
    for suite, second in (("before", 5), ("edge", 20), ("inside", 24), ("later", 35)):
        keep(suite, second, FAR if suite == "edge" else NEAR)
    top = files_of(work, root)
    expect(
        f"a file carries what the host kept since the landed round before it: {suites_of(top)}",
        suites_of(top) == [["before"], ["edge"], ["inside"]],
    )
    add_round(work, root, 40, (job("test_a"),), (OLD, FAR))
    top = files_of(work, root, top)
    expect("the next landing carries the last one", suites_of(top) == [["before"], ["edge"], ["inside"], ["later"]])
    first = metrics.file_names(root, top)[0]
    top = git.replaced_commit(root, top, {first: without_benches(git.show(root, top, first))})
    output = work / "all.sqlite"
    metrics.join(root, top, output)
    wanted = [
        (suite, "d" * 40, host, kernel, "jemalloc 5", "8 cores", "cell", kind, "us", second, 1.0, 99.0, 5)
        for suite, second, host, kernel in (
            ("edge", 20.0, "far", "1.0"),
            ("inside", 24.0, "near", "1.0"),
            ("later", 35.0, "near", "1.0"),
        )
        for kind in ("p50", "p99")
    ]
    query = (
        "SELECT suite, commit_id, host, kernel, versions, condition, name, kind, unit, median, least, most, runs "
        "FROM bench_values ORDER BY suite, kind"
    )
    found = read(output, query)
    expect(f"the join gives each number with its host, and takes a file with no such table: {found}", found == wanted)


def source_cases(expect: testing.Expect, work: Path, root: Path) -> None:
    """Hold a database that a different process replaces, and the rounds of a different repository."""
    add_round(work, root, 1, (job("test_a"),))
    with git.scratch_repository({"a.txt": b"a\n"}) as stranger:
        git.commit_all(stranger, "The first commit")
        expect("the rounds of a different repository get no file", metrics.missing_files(stranger, work, "HEAD") == {})
    rounds = metrics.landed_rounds(work)
    (work / database.FILE_NAME).rename(work / "earlier.sqlite")
    for title, jobs in (("with no round", ()), ("with a different round", (job("test_b"),))):
        if jobs:
            add_round(work, root, 9, jobs)
        else:
            with database.writing(work):
                pass
        said = refusal(lambda: metrics.image_of(work, rounds[0], {}))
        expect(f"a new database {title} gives no file for an earlier round: {said[-60:]}", "no more" in said)


def failure_cases(expect: testing.Expect, work: Path, root: Path) -> None:
    """Hold a revision with no file, a damaged file, a lost file of a day, and two names with one number."""
    output = work / "all.sqlite"
    output.write_bytes(b"an earlier output")
    for revision, text in (("no-branch", "has no revision"), ("HEAD", "holds no file")):
        said = refusal(functools.partial(metrics.join, root, revision, output))
        expect(f"the revision {revision} gives an error: {said}", text in said)
    add_round(work, root, 1, (job("test_a"),))
    first = files_of(work, root)
    name = metrics.file_names(root, first)[0]
    add_round(work, root, 2, (job("test_a"),))
    both = files_of(work, root, first)
    copy = {name.replace("200001", "200000"): changed_names(git.show(root, both, name))}
    planted: dict[str, dict[str, bytes | None]] = {
        "a lost file of a day": {name: None},
        "a damaged file": {name: b"no database"},
        "two names of one number": {**copy},
    }
    for title, change in planted.items():
        said = refusal(functools.partial(metrics.join, root, git.replaced_commit(root, both, change), output))
        expect(f"{title} gives an error: {said}", bool(said))
    damaged = git.replaced_commit(root, first, {name: b"no database"})
    said = refusal(functools.partial(metrics.missing_files, root, work, damaged))
    expect(f"a landing on a damaged file of its day gets an error, and no file with a wrong name: {said}", bool(said))
    rest = [item.name for item in work.iterdir() if item.name.startswith(".all")]
    expect("the earlier output is still there", output.read_bytes() == b"an earlier output" and rest == [])


def main(argv: list[str]) -> int:
    """Run each group of cases in a repository and a work directory of its own, and return 0 when each case holds."""

    def in_scratch(expect: testing.Expect) -> None:
        """Run the groups."""
        groups = (file_cases, join_cases, commit_cases, day_cases, bench_cases, source_cases, failure_cases)
        for group in groups:
            with git.scratch_repository({"a.txt": b"a\n"}) as root, tempfile.TemporaryDirectory(prefix="work-") as work:
                git.commit_all(root, "The first commit")
                group(expect, Path(work), root)

    return testing.run(__name__.removeprefix("assay."), argv, (in_scratch,))

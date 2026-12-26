"""The test of the branch that keeps the times of each landed commit (assay.loop.metrics), in a throwaway repository.

`guard selftest tests.loop.test_metrics` runs the test.  Each case writes one line.  Exit 0 when each case holds, else 1.
"""

import contextlib
import sqlite3
import tempfile
from collections.abc import Sequence
from dataclasses import replace
from pathlib import Path
from typing import Any
from unittest import mock

from assay.core import git, testing
from assay.loop import database, machine, metrics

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
) -> str:
    """Write one round with a value of its run in each table, and return its commit, which the repository holds."""
    commit = git.added_commit(root, None, {"run.txt": f"{work} {run}\n".encode()}, f"Change {run}\n")
    logs = work / "logs" / f"run-{run:06d}"
    if jobs:
        database.add_jobs(logs, "default", jobs)
        database.add_machines(logs, hosts)
    record = {
        "time": f"2026-12-26T20:{run // 60:02d}:{run % 60:02d}Z",
        "mode": "land",
        "base": False,
        "head": "a" * 40,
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


def refusal(root: Path, work: Path) -> str:
    """Return the text of the error of git in a call of publish(), or "" with no error."""
    try:
        metrics.publish(root, work)
    except git.GitError as problem:
        return str(problem)
    return ""


def publish_cases(expect: testing.Expect, work: Path, root: Path) -> None:
    """Hold the files of the branch: which rounds get one, what it holds, and a second call with nothing new."""
    head = git.commit_all(root, "The first commit")
    commit = add_round(work, root, 1, (job("test_a"), job("test_b", "far", database.COMPILE), job("test_a", attempt=1)))
    red_host = replace(NEAR, host="red-host")
    add_round(work, root, 2, (job("test_red", "red-host"),), (red_host,), landed=False)
    add_round(work, root, 3)
    expect("the first call gives a landed round with jobs a file", metrics.publish(root, work) == 1)
    first = git.resolve(root, metrics.BRANCH)
    names = metrics.file_names(root, metrics.BRANCH)
    expect(
        f"a red round and a round with no job get no file: {names}",
        names == [f"landings/2026-12/2026-12-26T200001Z-{commit[:12]}.sqlite"],
    )
    parents = git.run(root, "rev-list", "--parents", metrics.BRANCH).decode().split()
    expect("the branch starts with no parent, and HEAD does not move", parents == [first] and git.head(root) == head)
    path = work / "one.sqlite"
    path.write_bytes(git.show(root, metrics.BRANCH, names[0]) or b"")
    wanted, found = rows_of(work / database.FILE_NAME, [commit]), rows_of(path, [commit])
    different = [table for table in wanted if wanted[table] != found[table] or not wanted[table]]
    expect(f"the file holds each row of its round in each table: {different}", not different)
    content = path.read_bytes()
    strange = [text for text in (str(Path.home()), "test_red", "red-host") if text.encode() in content]
    expect(f"the file names no path of a home directory, and nothing of a different round: {strange}", not strange)
    expect("a call with nothing new writes no commit", metrics.publish(root, work) == 0)
    expect("the branch then stays", git.resolve(root, metrics.BRANCH) == first)


def join_cases(expect: testing.Expect, work: Path, root: Path) -> None:
    """Hold the joined database of two hosts, whose names, machines and runs have equal numbers with other meanings."""
    other = work / "other"
    other.mkdir()
    jobs = (job("test_a"), job("test_b", "far", database.COMPILE), job("test_a", attempt=1))
    ours = [add_round(work, root, run, jobs, hosts) for run, hosts in ((4, (OLD, FAR)), (5, (NEAR, FAR)))]
    theirs = [add_round(other, root, 4, (job("test_z", "far"), job("test_b"), job("test_a", "far")), (FAR, NEAR))]
    expect("the files of a second database stand beside the first ones",
           (metrics.publish(root, work), metrics.publish(root, other)) == (2, 1))  # fmt: skip
    output = work / "all.sqlite"
    output.write_bytes(b"an earlier output")
    counts = metrics.join(root, metrics.BRANCH, output)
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


def limit_cases(expect: testing.Expect, work: Path, root: Path) -> None:
    """Hold the jobs of an old landed round: they stay until the branch holds them, and then they go."""
    newest = database.KEPT_JOB_RUNS + 2
    runs = "SELECT DISTINCT run FROM jobs ORDER BY run"
    for run in (2, 3, newest):
        add_round(work, root, run, (job("test_a"),))
    kept = read(work / database.FILE_NAME, runs)
    git.swap_ref(root, metrics.BRANCH, git.added_commit(root, None, {"a": b""}, "Start\n"), git.NULL_OBJECT, "start")
    metrics.drop_published(root, work, metrics.landed_rounds(work))
    expect("a branch with no file of a round removes no job", read(work / database.FILE_NAME, runs) == kept)
    count = metrics.publish(root, work)
    rest = read(work / database.FILE_NAME, runs)
    expect(
        f"the jobs behind the limit go when the branch holds them, and the later ones stay: {rest}",
        count == 3 and rest == [(3,), (newest,)],
    )
    expect(
        "the round itself stays, and a later call neither adds nor loses a file",
        read(work / database.FILE_NAME, "SELECT run FROM rounds ORDER BY run") == kept
        and metrics.publish(root, work) == 0
        and len(metrics.file_names(root, metrics.BRANCH)) == 3,
    )


def source_cases(expect: testing.Expect, work: Path, root: Path) -> None:
    """Hold a database that a different process replaces, and the rounds of a different repository."""
    add_round(work, root, 1, (job("test_a"),))
    with git.scratch_repository() as stranger:
        expect(
            "the rounds of a different repository get no file and keep their jobs",
            metrics.publish(stranger, work) == 0
            and git.resolve(stranger, metrics.BRANCH) is None
            and len(metrics.landed_rounds(work)) == 1,
        )
    rounds = metrics.landed_rounds(work)
    (work / database.FILE_NAME).rename(work / "earlier.sqlite")
    for title, jobs in (("with no round", ()), ("with a different round", (job("test_b"),))):
        if jobs:
            add_round(work, root, 9, jobs)
        else:
            with database.writing(work):
                pass
        try:
            metrics.add_files(root, work, rounds)
            said = ""
        except database.DatabaseError as problem:
            said = str(problem)
        expect(f"a new database {title} gives no file for an earlier round: {said[-60:]}", "no more" in said)
    expect("the branch then does not start", git.resolve(root, metrics.BRANCH) is None)


def failure_cases(expect: testing.Expect, work: Path, root: Path) -> None:
    """Hold a branch that is not there, that git refuses to move or that moves, and a damaged file of the branch."""
    output = work / "all.sqlite"
    output.write_bytes(b"an earlier output")
    try:
        metrics.join(root, metrics.BRANCH, output)
        said = ""
    except git.GitError as problem:
        said = str(problem)
    expect(f"a repository with no branch gives an error: {said}", "has no revision" in said)
    expect("an error keeps the earlier output", output.read_bytes() == b"an earlier output")
    add_round(work, root, 1, (job("test_a"),))
    lock = root / ".git" / f"{metrics.BRANCH}.lock"
    lock.touch()
    said = refusal(root, work)
    lock.unlink()
    expect(f"a lock file that a stopped git left gives an error that names it: {said[-110:]}", f"{lock.name}" in said)
    swap = git.swap_ref
    late: list[str] = []

    def busy(where: Path, ref: str, new: str, old: str, message: str) -> bool:
        """Let a different landing add a file before each swap, up to the count of `most`."""
        if len(late) < most:
            late.append(f"{metrics.FOLDER}/2026-11/late-{len(late)}.sqlite")
            parent = None if old == git.NULL_OBJECT else old
            swap(where, ref, git.added_commit(where, parent, {late[-1]: b"no database"}, "Late\n"), old, "late")
        return swap(where, ref, new, old, message)

    with mock.patch.object(git, "swap_ref", busy):
        most = metrics.TRIES
        said = refusal(root, work)
        most += 1
        count = metrics.publish(root, work)
    names = metrics.file_names(root, metrics.BRANCH)
    expect(f"a branch that moves at each try gives an error: {said[-40:]}", "moved at each" in said)
    expect("a branch that moved keeps the files of the other landings", count == 1 and set(late) < set(names))
    try:
        metrics.join(root, metrics.BRANCH, output)
        said = ""
    except sqlite3.Error as problem:
        said = str(problem)
    expect(f"a damaged file of the branch gives an error: {said}", bool(said))
    rest = [item.name for item in work.iterdir() if item.name.startswith(".all")]
    expect("the earlier output is still there", output.read_bytes() == b"an earlier output" and rest == [])


def main(argv: list[str]) -> int:
    """Run each group of cases in a repository and a work directory of its own, and return 0 when each case holds."""

    def in_scratch(expect: testing.Expect) -> None:
        """Run the groups."""
        for group in (publish_cases, join_cases, limit_cases, source_cases, failure_cases):
            with git.scratch_repository({"a.txt": b"a\n"}) as root, tempfile.TemporaryDirectory(prefix="work-") as work:
                group(expect, Path(work), root)

    return testing.run(__name__.removeprefix("assay."), argv, (in_scratch,))

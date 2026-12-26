"""loop metrics — the branch that keeps the times of each landed commit, and the command that joins them.

usage: loop metrics OUTPUT [--revision REVISION]

Branch
    BRANCH is a branch of the repository with no commit of main.  It holds one small database of SQLite for each landed
    round of the gate that ran a job.  Such a file has the tables of assay.loop.database with the rows of its round:
    each test and each compile with its host, its wall time, its CPU time, its peak memory and its result, and the
    CPUs, the memory and the kernel of each host.  So the history stays when a host goes away, and it moves with the
    repository.

    git keeps each version of a file.  So a file never changes after its commit, and one database that grows would add
    its whole size with each landing.  The files are not in the tree of main, because each work tree would then hold a
    copy of all of them.

Write
    A landing adds the files that the branch lacks (publish()).  A landing that could not add its file thus leaves it
    to the next one.  The branch moves by compare-and-swap, so two landings at the same time lose no file.

    The source is the record of a round in the database of the gate.  A gate that a signal ends after the move of main
    and before that record has no landed round, so its commit gets no file.

Join
    `loop metrics OUTPUT` joins the files of the branch into one new database, with the view job_times over each landed
    commit:

        python3 utils/bin/loop metrics /tmp/metrics.sqlite
        sqlite3 /tmp/metrics.sqlite "SELECT commit_id, sum(cpu_seconds) FROM job_times GROUP BY commit_id"

    A joined round gets a number of its own, in the sequence of the landings.

`python3 utils/bin/guard selftest tests.loop.test_metrics` does the test of the module.
"""

import argparse
import contextlib
import os
import sqlite3
import sys
import tempfile
from collections.abc import Sequence
from dataclasses import dataclass
from pathlib import Path

from assay.core import git, paths
from assay.core import scratch as owned_scratch
from assay.core.exit import ExitCode
from assay.loop import database

BRANCH = "refs/heads/metrics"
FOLDER = "landings"
# The tries to move the branch.  A different landing moves it at the same time only when two lanes end together.
TRIES = 5
# The tables whose first column is the number of a round.
ROUND_TABLES = ("requests", "configurations", "steps", "notes", "focus", "memory_use", "host_use")


@dataclass(frozen=True, slots=True)
class Landed:
    """A landed round of the database of the gate: its number, its run, its end time and its last commit."""

    number: int
    run: int
    time: str
    commit: str

    @property
    def path(self) -> str:
        """Return the path of the file of the round on the branch.  The paths stand in the sequence of the landings."""
        return f"{FOLDER}/{self.time[:7]}/{self.time.replace(':', '')}-{self.commit[:12]}.sqlite"


def landed_rounds(work: Path) -> list[Landed]:
    """Return each landed round of a work directory that has a job, in the sequence of the rounds.

    Raises:
        database.DatabaseError: As database.opened()
    """
    query = (
        "SELECT id, run, time, final FROM rounds WHERE landed = 1 AND run > 0 "
        "AND EXISTS (SELECT 1 FROM jobs WHERE jobs.run = rounds.run) ORDER BY id"
    )
    with database.opened(work) as connection:
        return [Landed(*row) for row in connection.execute(query)]


def held_rounds(root: Path, rounds: Sequence[Landed]) -> list[Landed]:
    """Return the rounds whose commit a repository holds, because two repositories can share one work directory.

    Raises:
        git.GitError: If git fails
    """
    names = "".join(f"{item.commit}\n" for item in rounds).encode()
    kinds = git.run(root, "cat-file", "--batch-check=%(objecttype)", stdin=names).decode().splitlines()
    return [item for item, kind in zip(rounds, kinds, strict=True) if kind == "commit"]


def columns_of(connection: sqlite3.Connection, table: str) -> list[str]:
    """Return the names of the columns of a table of the main file of a connection."""
    return [row[1] for row in connection.execute(f"PRAGMA main.table_info({table})")]


def copy_rows(connection: sqlite3.Connection, source: str, table: str, condition: str, number: int) -> None:
    """Copy the rows of a table that match a condition with one number from an attached file."""
    columns = ", ".join(columns_of(connection, table))
    query = f"INSERT INTO main.{table} ({columns}) SELECT {columns} FROM {source}.{table} WHERE {condition}"
    connection.execute(query, (number,) if "?" in condition else ())


def image_of(work: Path, landed: Landed) -> bytes:
    """Return the bytes of a database with the rows of one round.

    A name keeps its number, so the names of two rounds have the same bytes and git packs them well.  The path of the
    logs stays out, and the notes give the home directory as ~, because the repository names no path of a person.
    Complexity: linear in the jobs of the round.

    A different process can replace a damaged database after the caller read its rounds.  The function then refuses the
    copy, because a file with no job would take the path of the round for good.

    Raises:
        database.DatabaseError: As database.opened(), or if the database holds the round or its jobs no more
        sqlite3.Error: If a statement fails
    """
    with owned_scratch.owned_directory("metrics") as scratch, database.opened(work):
        path = Path(scratch, "landing.sqlite")
        with contextlib.closing(sqlite3.connect(f"{path.as_uri()}?mode=rwc", uri=True, autocommit=True)) as part:
            database.write_schema(part)
            part.execute("ATTACH DATABASE ? AS gate", (f"{(work / database.FILE_NAME).absolute().as_uri()}?mode=ro",))
            part.execute("BEGIN")
            copy_rows(part, "gate", "rounds", "id = ?", landed.number)
            part.execute("UPDATE main.rounds SET logs = ''")
            for table in ROUND_TABLES:
                copy_rows(part, "gate", table, "round = ?", landed.number)
            part.execute("UPDATE main.notes SET text = replace(text, ?, '~')", (str(Path.home()),))
            for table in ("jobs", "run_machines"):
                copy_rows(part, "gate", table, "run = ?", landed.run)
            commits = part.execute("SELECT final FROM main.rounds").fetchall()
            if commits != [(landed.commit,)] or part.execute("SELECT 1 FROM main.jobs LIMIT 1").fetchone() is None:
                raise database.DatabaseError(
                    f"the database of {work} holds the round {landed.number} of the commit {landed.commit[:12]} no more"
                )
            used = " UNION ".join(f"SELECT {name} FROM main.jobs" for name in ("configuration", "name", "host"))
            copy_rows(part, "gate", "names", f"id IN ({used} UNION SELECT host FROM main.run_machines)", 0)
            copy_rows(part, "gate", "machines", "id IN (SELECT machine FROM main.run_machines)", 0)
            part.execute("COMMIT")
            part.execute("DETACH DATABASE gate")
            part.execute("VACUUM")
        return path.read_bytes()


def file_names(root: Path, revision: str) -> list[str]:
    """Return the path of each file of a revision of the branch, in the sequence of the landings.

    Raises:
        git.GitError: If the revision names no commit, or git fails
    """
    return sorted(git.null_separated(git.run(root, "ls-tree", "-r", "-z", "--name-only", revision, "--", f"{FOLDER}/")))


def publish(root: Path, work: Path) -> int:
    """Add a file for each landed round that the branch lacks, and return the count of the new files.

    The jobs of an old round then leave the database of the gate, because the branch holds them (drop_published()).
    Complexity: linear in the files of the branch and in the jobs of the new rounds.

    Raises:
        database.DatabaseError: As database.opened()
        git.GitError: If git fails, or the branch moves at each of TRIES tries
        sqlite3.Error: If a statement fails
    """
    rounds = held_rounds(root, landed_rounds(work))
    count = add_files(root, work, rounds)
    drop_published(root, work, rounds)
    return count


def drop_published(root: Path, work: Path, rounds: Sequence[Landed]) -> None:
    """Remove the jobs of each round behind the limit of database.KEPT_JOB_RUNS whose file the branch holds.

    Raises:
        database.DatabaseError: As database.opened()
        git.GitError: If git fails
    """
    last = database.newest_run(work) - database.KEPT_JOB_RUNS
    old = [item for item in rounds if item.run <= last]
    if not old:
        return
    held = set(file_names(root, BRANCH))
    with database.writing(work) as connection:
        connection.executemany("DELETE FROM jobs WHERE run = ?", [(item.run,) for item in old if item.path in held])


def add_files(root: Path, work: Path, rounds: Sequence[Landed]) -> int:
    """Move the branch to a commit with the file of each round that it lacks, and return their count.

    Raises:
        database.DatabaseError: As database.opened()
        git.GitError: If git fails or refuses the move, or the branch moves at each of TRIES tries
        sqlite3.Error: If a statement fails
    """
    images: dict[str, bytes] = {}
    for _ in range(TRIES):
        parent = git.resolve(root, BRANCH)
        held = set(file_names(root, parent)) if parent is not None else set()
        missing = [item for item in rounds if item.path not in held]
        if not missing:
            return 0
        for item in missing:
            if item.path not in images:
                images[item.path] = image_of(work, item)
        shown = missing[0].commit[:12] if len(missing) == 1 else f"{len(missing)} landed commits"
        subject = f"Add the metrics of {shown}"
        commit = git.added_commit(root, parent, {item.path: images[item.path] for item in missing}, f"{subject}\n")
        if git.swap_ref(root, BRANCH, commit, parent or git.NULL_OBJECT, f"loop land: {subject}"):
            return len(missing)
        if git.resolve(root, BRANCH) == parent:
            raise git.GitError(
                f"git refuses to move the branch {BRANCH} of {root}, which no other process moved.  Look for the file "
                f"{BRANCH}.lock in the git directory, and for a branch whose name starts with metrics/"
            )
    raise git.GitError(f"the branch {BRANCH} of {root} moved at each of {TRIES} tries")


def add_part(whole: sqlite3.Connection, part: Path, number: int) -> None:
    """Add the rows of one file of the branch to a joined database, as the round and the run `number`.

    The names and the machines of two files can have different numbers, so the function joins them by their text.

    Raises:
        sqlite3.Error: If a statement fails, for example for a damaged file
    """
    facts = ", ".join(database.FACT_TYPES)
    whole.execute("ATTACH DATABASE ? AS part", (f"{part.as_uri()}?mode=ro",))
    try:
        whole.execute("BEGIN")
        rest = ", ".join(name for name in columns_of(whole, "rounds") if name not in ("id", "run"))
        whole.execute(
            f"INSERT INTO main.rounds (id, run, {rest}) SELECT ?, ?, {rest} FROM part.rounds", (number, number)
        )
        for table in ROUND_TABLES:
            rest = ", ".join(columns_of(whole, table)[1:])
            whole.execute(f"INSERT INTO main.{table} (round, {rest}) SELECT ?, {rest} FROM part.{table}", (number,))
        whole.execute("INSERT OR IGNORE INTO main.names (name) SELECT name FROM part.names")
        whole.execute(f"INSERT OR IGNORE INTO main.machines ({facts}) SELECT {facts} FROM part.machines")
        whole.execute("CREATE TEMP TABLE number_of AS SELECT old.id AS old, new.id AS new "
                      "FROM part.names AS old JOIN main.names AS new USING (name)")  # fmt: skip
        whole.execute("CREATE UNIQUE INDEX temp.number_of_old ON number_of (old)")
        whole.execute(
            "INSERT INTO main.jobs (run, configuration, kind, name, attempt, host, wall_ms, cpu_ms, peak_kb, result) "
            "SELECT ?, configuration.new, kind, name.new, attempt, host.new, wall_ms, cpu_ms, peak_kb, result "
            "FROM part.jobs AS job JOIN number_of AS configuration ON configuration.old = job.configuration "
            "JOIN number_of AS name ON name.old = job.name JOIN number_of AS host ON host.old = job.host",
            (number,),
        )
        equal = " AND ".join(f"old.{name} = new.{name}" for name in database.FACT_TYPES)
        whole.execute(
            "INSERT INTO main.run_machines (run, host, machine) SELECT ?, host.new, new.id FROM part.run_machines AS used "
            "JOIN number_of AS host ON host.old = used.host JOIN part.machines AS old ON old.id = used.machine "
            f"JOIN main.machines AS new ON {equal}",
            (number,),
        )
        whole.execute("DROP TABLE number_of")
        whole.execute("COMMIT")
    except BaseException:
        if whole.in_transaction:
            whole.execute("ROLLBACK")
        raise
    finally:
        whole.execute("DETACH DATABASE part")


def join(root: Path, revision: str, output: Path) -> tuple[int, int]:
    """Write one database with each file of a revision of the branch, and return its rounds and its jobs.

    The function writes a file beside `output` and renames it at the end, so a stop leaves an earlier output as it was.
    Complexity: linear in the jobs of the files.

    Raises:
        git.GitError: If the revision names no commit, or git fails
        OSError: If the output cannot be written
        sqlite3.Error: If a file of the branch is no database, or a statement fails
    """
    if git.resolve(root, revision) is None:
        raise git.GitError(f"the repository has no revision {revision}.  The next landing of the gate makes {BRANCH}")
    staging = output.absolute().with_name(f".{output.name}.{os.getpid()}")
    try:
        with (
            tempfile.TemporaryDirectory(prefix="metrics-") as scratch,
            contextlib.closing(sqlite3.connect(f"{staging.as_uri()}?mode=rwc", uri=True, autocommit=True)) as whole,
        ):
            database.write_schema(whole)
            part = Path(scratch, "part.sqlite")
            for number, name in enumerate(file_names(root, revision), 1):
                part.write_bytes(git.blobs(root, [f"{revision}:{name}"])[0] or b"")
                add_part(whole, part, number)
            counts = whole.execute("SELECT (SELECT count(*) FROM rounds), (SELECT count(*) FROM jobs)").fetchone()
        os.replace(staging, output)
        return int(counts[0]), int(counts[1])
    finally:
        staging.unlink(missing_ok=True)


def main(argv: list[str]) -> int:
    """Join the files of the branch into one database, and print its counts."""
    parser = argparse.ArgumentParser(prog="loop metrics", description="join the times of each landed commit")
    parser.add_argument("output", type=Path, metavar="OUTPUT", help="the database to write")
    parser.add_argument("--revision", default=BRANCH, help=f"the revision that holds the files (preset: {BRANCH})")
    options = parser.parse_args(argv)
    try:
        rounds, jobs = join(paths.REPO_ROOT, options.revision, options.output)
    except (git.GitError, OSError, sqlite3.Error) as problem:
        print(f"loop metrics: {problem}", file=sys.stderr)
        return ExitCode.TOOL_FAILED
    print(f"loop metrics: {options.output} holds {jobs} jobs of {rounds} landed commits")
    return ExitCode.OK

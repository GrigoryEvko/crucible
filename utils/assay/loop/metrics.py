"""loop metrics — the times of each landed commit in the tree of main, and the command that joins them.

usage: loop metrics OUTPUT [--revision REVISION]
       loop metrics --bench SUITE [--before DATE] [--all] [--revision REVISION]

Files
    FOLDER in the tree holds one small database of SQLite for each landed round of the gate that ran a job:

        test/metrics/2026-12/27/2026-12-27T101840Z-196dd152e243.sqlite

    The name gives the end of the round and the landed commit.  The file holds each measurement of the round, and no
    row is left out or summed up:
        class_jobs      each test and each compile with its wall time, its CPU time and its peak memory
        classes         the configuration, the kind, the attempt, the host and the result of a set of jobs
        names           the names of the tests, the outputs, the configurations and the hosts (the names of a day)
        memory_samples  the memory of the host in each second
        machines        the CPUs, the memory and the kernel of each host
    The other tables are those of assay.loop.database: the round, its requests, its steps and its notes.  So the
    history stays when a host goes away, and it moves with the repository.

Measurements of the benches
    A command such as `loop beside` measures a bench outside of a landing (assay.loop.bench_rows).  The file of a round
    also holds each such measurement that the host kept after the end of the landed round before it, up to the end of
    the round itself, in the tables bench_runs and bench_rows.  `loop metrics --bench SUITE` compares two of them.

    A file never changes after its commit, because git keeps each version of a file.  No build and no test reads the
    folder, and the farm does not send it to a second host (SKIPPED_FOLDERS of assay.loop.farm).

Names of a day
    The names are more than half of the bytes of a round, and two rounds have nearly the same names.  So a file holds
    only the names that no earlier file of its day holds, and the files of one day have one set of numbers.  On
    2026-12-27, the 28 landings of a day with 300,000 jobs took 6.9 MB.  With all names in each file they took 18 MB.

Write
    A landing adds the file of each landed round that its commit lacks (missing_files()).  The files go into the last
    commit of the landing, beside the ledgers that the gate folds (assay.loop.land).  The time of a round is known
    after its landing, so the next landing carries its file.  A landing that could not add a file leaves it to the
    next one.  The database of the gate keeps the rows of every round too.

    The source is the record of a round in the database of the gate.  A gate that a signal ends after the move of main
    and before that record has no landed round, so its commit gets no file.

Join
    `loop metrics OUTPUT` joins the files of a revision into one new database, with the view job_times over each landed
    commit:

        python3 utils/bin/loop metrics /tmp/metrics.sqlite
        sqlite3 /tmp/metrics.sqlite "SELECT commit_id, sum(cpu_seconds) FROM job_times GROUP BY commit_id"

    A joined round gets a number of its own, in the sequence of the landings.

    Most files from before 2026-12-31 name a commit that no branch holds: the commit of the landing before the times
    of earlier landings went into it.  The next landing started from the commit that landed, so the join gives such
    a round the `head` of the round after it (name_landed_commits()).

`python3 utils/bin/guard selftest tests.loop.test_metrics` does the test of the module.
"""

import argparse
import bisect
import calendar
import contextlib
import itertools
import os
import sqlite3
import sys
import time
from collections.abc import Container, Iterable, Iterator, Sequence
from dataclasses import dataclass
from pathlib import Path

from assay.core import git, paths
from assay.core.exit import ExitCode
from assay.loop import database

FOLDER = "test/metrics"
SUFFIX = ".sqlite"
# The letters of a day at the start of the name of a file, such as 2026-12-27.
DAY_LETTERS = 10
# The bytes of one page.  A file has about 25 tables and indexes, and each one takes a page or more.
PAGE_BYTES = 1024
# The tables whose first column is the number of a round, and those whose first column is the number of a run.
ROUND_TABLES = ("requests", "configurations", "steps", "notes", "focus", "memory_use", "host_use")
RUN_TABLES = ("memory_samples",)
# The measurements of the benches, which name no run of the gate (the measurements of the benches).
BENCH_TABLES = ("bench_runs", "bench_rows")
# The kills of a round have a number of their own as the first column, and the number of the run as the second one.
KILLS = "kills"
# What a file takes from the schema of the gate.  The jobs and the names have a smaller form (SCHEMA).
KEPT_TABLES = frozenset({"rounds", *ROUND_TABLES, *RUN_TABLES, *BENCH_TABLES, KILLS, "machines", "run_machines"})
SCHEMA = """
CREATE TABLE names (id INTEGER PRIMARY KEY, name TEXT NOT NULL) STRICT;
CREATE TABLE classes (
    id INTEGER PRIMARY KEY, configuration INTEGER NOT NULL, kind TEXT NOT NULL, attempt INTEGER NOT NULL,
    host INTEGER NOT NULL, result TEXT NOT NULL) STRICT;
CREATE TABLE class_jobs (
    class INTEGER NOT NULL, name INTEGER NOT NULL, wall_ms INTEGER NOT NULL, cpu_ms INTEGER, peak_kb INTEGER,
    PRIMARY KEY (class, name)) STRICT, WITHOUT ROWID;
"""


@dataclass(frozen=True, slots=True)
class Landed:
    """A landed round of the database of the gate: its number, its run, its end time and its last commit."""

    number: int
    run: int
    time: str
    commit: str

    @property
    def path(self) -> str:
        """Return the path of the file of the round.  The paths stand in the sequence of the landings."""
        name = f"{self.time.replace(':', '')}-{self.commit[:12]}{SUFFIX}"
        return f"{FOLDER}/{self.time[:7]}/{self.time[8:10]}/{name}"


def day_of(path: str) -> str:
    """Return the day of a file, such as 2026-12-27, from its name (the names of a day)."""
    return os.path.basename(path)[:DAY_LETTERS]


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


def file_names(root: Path, revision: str) -> list[str]:
    """Return the path of each file of a revision, in the sequence of the landings.

    Raises:
        git.GitError: If the revision names no commit, or git fails
    """
    listed = git.null_separated(git.run(root, "ls-tree", "-r", "-z", "--name-only", revision, "--", f"{FOLDER}/"))
    return sorted(name for name in listed if name.endswith(SUFFIX))


@contextlib.contextmanager
def database_of(image: bytes) -> Iterator[sqlite3.Connection]:
    """Give a connection to a copy of a database in memory for the block.

    Raises:
        sqlite3.Error: If the bytes are no database
    """
    with contextlib.closing(sqlite3.connect(":memory:", autocommit=True)) as connection:
        connection.deserialize(image)
        yield connection


def names_of(images: Iterable[bytes]) -> dict[str, int]:
    """Return the number of each name in the files of one day (the names of a day).

    Raises:
        sqlite3.Error: If a file is no database
        ValueError: If two names have one number
    """
    numbers: dict[str, int] = {}
    for image in images:
        with database_of(image) as part:
            numbers.update((name, number) for number, name in part.execute("SELECT id, name FROM names"))
    if len(set(numbers.values())) != len(numbers):
        raise ValueError(f"two names of one day in {FOLDER}/ have the same number")
    return numbers


def columns_of(connection: sqlite3.Connection, table: str) -> list[str]:
    """Return the names of the columns of a table of the main file of a connection."""
    return [row[1] for row in connection.execute(f"PRAGMA main.table_info({table})")]


def copy_rows(connection: sqlite3.Connection, table: str, condition: str, number: int) -> None:
    """Copy the rows of a table of the attached database `gate` that match a condition with one number."""
    columns = ", ".join(columns_of(connection, table))
    connection.execute(
        f"INSERT INTO main.{table} ({columns}) SELECT {columns} FROM gate.{table} WHERE {condition}", (number,)
    )


def write_part_schema(part: sqlite3.Connection) -> None:
    """Give an empty database the tables of a file: KEPT_TABLES of the gate, and SCHEMA."""
    database.write_schema(part)
    query = "SELECT type, name FROM sqlite_schema WHERE sql IS NOT NULL ORDER BY type = 'table', name"
    for kind, name in part.execute(query).fetchall():
        if kind != "table" or name not in KEPT_TABLES:
            part.execute(f"DROP {kind} IF EXISTS {name}")
    part.executescript(SCHEMA)


def copy_jobs(part: sqlite3.Connection, run: int, numbers: dict[str, int]) -> None:
    """Copy each job of a run and the hosts of the run from the attached database `gate`, with the names of the day.

    `numbers` has the number of each name that an earlier file of the day holds.  The function adds the new names to it
    and to the file.  Complexity: linear in the jobs of the run.
    """
    used = " UNION ".join(
        f"SELECT {name} FROM gate.jobs WHERE run = :run" for name in ("configuration", "name", "host")
    )
    query = (
        f"SELECT id, name FROM gate.names WHERE id IN ({used} UNION SELECT host FROM gate.run_machines WHERE run = :run) "
        "ORDER BY name"
    )
    found = part.execute(query, {"run": run}).fetchall()
    later = itertools.count(max(numbers.values(), default=0) + 1)
    new = [(next(later), name) for _, name in found if name not in numbers]
    numbers.update((name, number) for number, name in new)
    part.executemany("INSERT INTO main.names (id, name) VALUES (?, ?)", new)
    part.execute("CREATE TEMP TABLE number_of (old INTEGER PRIMARY KEY, new INTEGER NOT NULL)")
    part.executemany("INSERT INTO number_of VALUES (?, ?)", [(old, numbers[name]) for old, name in found])
    part.execute(
        "INSERT INTO main.classes (configuration, kind, attempt, host, result) "
        "SELECT DISTINCT configuration.new, kind, attempt, host.new, result FROM gate.jobs AS job "
        "JOIN number_of AS configuration ON configuration.old = job.configuration "
        "JOIN number_of AS host ON host.old = job.host WHERE run = ? ORDER BY 1, 2, 3, 4, 5",
        (run,),
    )
    part.execute(
        "INSERT INTO main.class_jobs (class, name, wall_ms, cpu_ms, peak_kb) "
        "SELECT classes.id, name.new, wall_ms, cpu_ms, peak_kb FROM gate.jobs AS job "
        "JOIN number_of AS configuration ON configuration.old = job.configuration "
        "JOIN number_of AS host ON host.old = job.host JOIN number_of AS name ON name.old = job.name "
        "JOIN main.classes AS classes ON (classes.configuration, classes.kind, classes.attempt, classes.host, "
        "classes.result) = (configuration.new, job.kind, job.attempt, host.new, job.result) WHERE run = ?",
        (run,),
    )
    part.execute(
        "INSERT INTO main.run_machines (run, host, machine) SELECT run, host.new, machine FROM gate.run_machines AS used "
        "JOIN number_of AS host ON host.old = used.host WHERE run = ?",
        (run,),
    )
    part.execute("DROP TABLE number_of")


def has_table(connection: sqlite3.Connection, schema: str, table: str) -> bool:
    """Tell if a database of a connection, such as main or an attached one, has a table."""
    found = connection.execute(f"SELECT 1 FROM {schema}.sqlite_schema WHERE type = 'table' AND name = ?", (table,))
    return found.fetchone() is not None


def copy_bench_runs(part: sqlite3.Connection, since: str, until: str) -> None:
    """Copy the measurements of the benches that the attached database `gate` kept after `since`, up to `until`.

    Each measurement comes with its rows and its host.  A gate that no writer with these tables opened has none.
    Complexity: linear in the copied rows.
    """
    if not has_table(part, "gate", "bench_runs"):
        return
    window = {"since": since, "until": until}
    chosen = "FROM gate.bench_runs WHERE kept > :since AND kept <= :until"
    for table, condition in (
        ("machines", f"id IN (SELECT machine {chosen})"),
        ("bench_runs", f"id IN (SELECT id {chosen})"),
        ("bench_rows", f"bench_run IN (SELECT id {chosen})"),
    ):
        columns = ", ".join(columns_of(part, table))
        query = f"INSERT OR IGNORE INTO main.{table} ({columns}) SELECT {columns} FROM gate.{table} WHERE {condition}"
        part.execute(query, window)


def image_of(work: Path, landed: Landed, numbers: dict[str, int], since: str = "") -> bytes:
    """Return the bytes of the file of one round, and add its new names to the numbers of its day.

    The path of the logs stays out, and the notes give the home directory as ~, because the repository names no path of
    a person.  `since` is the end of the landed round before this one, or "" for the first one (the measurements of the
    benches).  Complexity: linear in the jobs of the round.

    A different process can replace a damaged database after the caller read its rounds.  The function then refuses the
    copy, because a file with no job would take the path of the round for good.

    Raises:
        database.DatabaseError: As database.opened(), or if the database holds the round or its jobs no more
        sqlite3.Error: If a statement fails
    """
    source = f"{(work / database.FILE_NAME).absolute().as_uri()}?mode=ro"
    with (
        database.opened(work),
        contextlib.closing(sqlite3.connect("file::memory:", uri=True, autocommit=True)) as part,
    ):
        part.execute(f"PRAGMA page_size = {PAGE_BYTES}")
        write_part_schema(part)
        part.execute("ATTACH DATABASE ? AS gate", (source,))
        part.execute("BEGIN")
        copy_rows(part, "rounds", "id = ?", landed.number)
        part.execute("UPDATE main.rounds SET logs = ''")
        for table in ROUND_TABLES:
            copy_rows(part, table, "round = ?", landed.number)
        part.execute("UPDATE main.notes SET text = replace(text, ?, '~')", (str(Path.home()),))
        for table in (*RUN_TABLES, KILLS):
            copy_rows(part, table, "run = ?", landed.run)
        part.execute(f"UPDATE main.{KILLS} SET problem = replace(problem, ?, '~')", (str(Path.home()),))
        copy_rows(part, "machines", "id IN (SELECT machine FROM gate.run_machines WHERE run = ?)", landed.run)
        copy_bench_runs(part, since, landed.time)
        copy_jobs(part, landed.run, numbers)
        part.execute("COMMIT")
        wanted = part.execute("SELECT count(*) FROM gate.jobs WHERE run = ?", (landed.run,)).fetchone()[0]
        held = part.execute("SELECT count(*) FROM main.class_jobs").fetchone()[0]
        if part.execute("SELECT final FROM main.rounds").fetchall() != [(landed.commit,)] or not held == wanted > 0:
            raise database.DatabaseError(
                f"the database of {work} holds the round {landed.number} of the commit {landed.commit[:12]} no more"
            )
        part.execute("DETACH DATABASE gate")
        part.execute("VACUUM")
        return part.serialize()


def missing_files(root: Path, work: Path, revision: str) -> dict[str, bytes]:
    """Return the file of each landed round that a revision lacks, by its path (the write).

    Complexity: linear in the files of the days of these rounds, and in the jobs of the rounds.

    Raises:
        database.DatabaseError: As image_of()
        git.GitError: If git fails, or the revision names no commit
        sqlite3.Error: If a file of the revision is no database, or a statement fails
        ValueError: As names_of()
    """
    held = file_names(root, revision)
    known = frozenset(held)
    landed = held_rounds(root, landed_rounds(work))
    ends = ("", *sorted(item.time for item in landed))
    missing = [item for item in landed if item.path not in known]
    files: dict[str, bytes] = {}
    for day, rounds in itertools.groupby(sorted(missing, key=lambda item: item.path), lambda item: day_of(item.path)):
        earlier = [f"{revision}:{name}" for name in held if day_of(name) == day]
        numbers = names_of(image or b"" for image in git.blobs(root, earlier)) if earlier else {}
        for item in rounds:
            files[item.path] = image_of(work, item, numbers, ends[bisect.bisect_left(ends, item.time) - 1])
    return files


def add_bench_runs(whole: sqlite3.Connection, equal: str) -> None:
    """Add the measurements of the benches of the attached database `part`, with numbers after those of the others.

    `equal` is the condition that two rows `old` and `new` of machines hold the same facts.
    """
    last = whole.execute("SELECT coalesce(max(id), 0) FROM main.bench_runs").fetchone()[0]
    rest = ", ".join(name for name in columns_of(whole, "bench_runs") if name not in ("id", "machine"))
    whole.execute(
        f"INSERT INTO main.bench_runs (id, machine, {rest}) SELECT run.id + ?, new.id, {rest} "
        "FROM part.bench_runs AS run JOIN part.machines AS old ON old.id = run.machine "
        f"JOIN main.machines AS new ON {equal}",
        (last,),
    )
    first, *others = columns_of(whole, "bench_rows")
    rest = ", ".join(others)
    whole.execute(
        f"INSERT INTO main.bench_rows ({first}, {rest}) SELECT {first} + ?, {rest} FROM part.bench_rows", (last,)
    )


def add_part(whole: sqlite3.Connection, image: bytes, names: dict[int, str], number: int) -> None:
    """Add the rows of one file to a joined database, as the round and the run `number`.

    `names` has each name of the day of the file by its number.  The names and the machines of two files can have
    different numbers, so the function joins them by their text.

    Raises:
        sqlite3.Error: If a statement fails, for example for a damaged file
    """
    facts = ", ".join(database.FACT_TYPES)
    whole.execute("ATTACH DATABASE ':memory:' AS part")
    try:
        whole.deserialize(image, name="part")
        whole.execute("BEGIN")
        rest = ", ".join(name for name in columns_of(whole, "rounds") if name not in ("id", "run"))
        whole.execute(
            f"INSERT INTO main.rounds (id, run, {rest}) SELECT ?, ?, {rest} FROM part.rounds", (number, number)
        )
        for table in (*ROUND_TABLES, *RUN_TABLES):
            first, *others = columns_of(whole, table)
            rest = ", ".join(others)
            whole.execute(f"INSERT INTO main.{table} ({first}, {rest}) SELECT ?, {rest} FROM part.{table}", (number,))
        rest = ", ".join(columns_of(whole, KILLS)[2:])
        whole.execute(f"INSERT INTO main.{KILLS} (run, {rest}) SELECT ?, {rest} FROM part.{KILLS}", (number,))
        whole.execute(f"INSERT OR IGNORE INTO main.machines ({facts}) SELECT {facts} FROM part.machines")
        used = "SELECT name FROM part.class_jobs UNION SELECT configuration FROM part.classes " \
               "UNION SELECT host FROM part.classes UNION SELECT host FROM part.run_machines"  # fmt: skip
        found = [(old, names[old]) for (old,) in whole.execute(used).fetchall()]
        whole.executemany("INSERT OR IGNORE INTO main.names (name) VALUES (?)", [(name,) for _, name in found])
        whole.execute("CREATE TEMP TABLE number_of (old INTEGER PRIMARY KEY, new INTEGER NOT NULL)")
        whole.executemany("INSERT INTO number_of SELECT ?, id FROM main.names WHERE name = ?", found)
        whole.execute(
            "INSERT INTO main.jobs (run, configuration, kind, name, attempt, host, wall_ms, cpu_ms, peak_kb, result) "
            "SELECT ?, configuration.new, kind, name.new, attempt, host.new, wall_ms, cpu_ms, peak_kb, result "
            "FROM part.class_jobs AS job JOIN part.classes AS classes ON classes.id = job.class "
            "JOIN number_of AS configuration ON configuration.old = classes.configuration "
            "JOIN number_of AS name ON name.old = job.name JOIN number_of AS host ON host.old = classes.host",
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
        if has_table(whole, "part", "bench_runs"):
            add_bench_runs(whole, equal)
        whole.execute("COMMIT")
    except BaseException:
        if whole.in_transaction:
            whole.execute("ROLLBACK")
        raise
    finally:
        whole.execute("DETACH DATABASE part")


def name_landed_commits(whole: sqlite3.Connection, held: Container[str]) -> None:
    """Name the commit of the branch in each round whose commit the branch does not hold (the join).

    `held` has each commit of the branch.  A round keeps its commit when the round after it started from no commit of
    the branch, or when no round came after it.  Complexity: linear in the rounds.

    Raises:
        sqlite3.Error: If a statement fails
    """
    rounds = whole.execute("SELECT id, head, final FROM rounds ORDER BY id").fetchall()
    named = [
        (head, number)
        for (number, _, final), (_, head, _) in itertools.pairwise(rounds)
        if final not in held and head in held
    ]
    whole.executemany("UPDATE rounds SET final = ? WHERE id = ?", named)


def day_images(root: Path, revision: str) -> Iterator[list[bytes]]:
    """Give the bytes of each file of a revision, one day at a time, in the sequence of the landings.

    Raises:
        git.GitError: If the revision names no commit, or git fails
    """
    for _, day in itertools.groupby(file_names(root, revision), day_of):
        yield [image or b"" for image in git.blobs(root, [f"{revision}:{name}" for name in day])]


def join(root: Path, revision: str, output: Path) -> tuple[int, int]:
    """Write one database with each file of a revision, and return its rounds and its jobs.

    The function writes a file beside `output` and renames it at the end, so a stop leaves an earlier output as it was.
    It holds the files of one day at a time.  Complexity: linear in the jobs of the files.

    Raises:
        git.GitError: If the revision names no commit or holds no file, or git fails
        KeyError: If a file names a number that no file of its day has
        OSError: If the output cannot be written
        sqlite3.Error: If a file is no database, or a statement fails
        ValueError: As names_of()
    """
    if git.resolve(root, revision) is None:
        raise git.GitError(f"the repository has no revision {revision}")
    if not file_names(root, revision):
        raise git.GitError(f"the revision {revision} holds no file in {FOLDER}/")
    staging = output.absolute().with_name(f".{output.name}.{os.getpid()}")
    numbers = itertools.count(1)
    try:
        with contextlib.closing(sqlite3.connect(f"{staging.as_uri()}?mode=rwc", uri=True, autocommit=True)) as whole:
            database.write_schema(whole)
            for images in day_images(root, revision):
                names = {number: name for name, number in names_of(images).items()}
                for image in images:
                    add_part(whole, image, names, next(numbers))
            name_landed_commits(whole, frozenset(git.run(root, "rev-list", revision).decode().split()))
            counts = whole.execute("SELECT (SELECT count(*) FROM rounds), (SELECT count(*) FROM jobs)").fetchone()
        os.replace(staging, output)
        return int(counts[0]), int(counts[1])
    finally:
        staging.unlink(missing_ok=True)


def seconds_of(text: str) -> int:
    """Return the start of a day in UTC, such as 2026-12-30, in seconds since 1970.

    Raises:
        ValueError: If the text is no date
    """
    return calendar.timegm(time.strptime(text, "%Y-%m-%d"))


def print_compare(options: argparse.Namespace) -> int:
    """Print the compare of two measurements of a suite (assay.loop.bench_rows)."""
    from assay.loop import bench_rows

    try:
        lines = bench_rows.compare(paths.REPO_ROOT, options.revision, options.bench, options.before, options.is_every)
    except (bench_rows.BenchRowsError, git.GitError) as problem:
        print(f"loop metrics: {problem}", file=sys.stderr)
        return ExitCode.TOOL_FAILED
    if not lines:
        print(
            f"loop metrics: {options.revision} holds no commit with a measurement of {options.bench}", file=sys.stderr
        )
        return ExitCode.FINDINGS
    print("\n".join(lines))
    return ExitCode.OK


def main(argv: list[str]) -> int:
    """Join the files of a revision into one database and print its counts, or compare two measurements of a suite."""
    parser = argparse.ArgumentParser(
        prog="loop metrics",
        description="join the times of each landed commit, or compare two measurements of a suite of benches",
    )
    parser.add_argument("output", type=Path, metavar="OUTPUT", nargs="?", help="the database to write")
    parser.add_argument("--revision", default="HEAD", help="the revision that holds the files (preset: HEAD)")
    parser.add_argument("--bench", metavar="SUITE", help="compare two measurements of this suite, such as beside")
    parser.add_argument(
        "--before", type=seconds_of, metavar="DATE", help="with --bench: the earlier commit stands before this day"
    )
    parser.add_argument("--all", dest="is_every", action="store_true", help="with --bench: print the level rows too")
    options = parser.parse_args(argv)
    if (options.output is None) == (options.bench is None):
        parser.error("give one of OUTPUT and --bench SUITE")
    if options.bench is not None:
        return print_compare(options)
    try:
        rounds, jobs = join(paths.REPO_ROOT, options.revision, options.output)
    except (git.GitError, KeyError, OSError, sqlite3.Error, ValueError) as problem:
        print(f"loop metrics: {problem}", file=sys.stderr)
        return ExitCode.TOOL_FAILED
    print(f"loop metrics: {options.output} holds {jobs} jobs of {rounds} landed commits")
    return ExitCode.OK

"""database — the one database of the landing gate: its rounds, the time of each job, and the samples of each run.

File
    FILE_NAME of the work directory of the gate is a database of SQLite.  Each process of the gate opens it for one
    short transaction (opened(), writing()).  The file is in the WAL mode, so a reader and one writer never wait for
    each other, and a second writer waits at most BUSY_S.  sqlite3(1) and each other tool of SQLite can read it.

Runs and rounds
    A run is one run of the gate, and its number is the number of the folder of its logs, such as 5508 for run-005508
    (place_of()).  A round is the record of a run, which the landing writes at the end of a batch.  The rows of a run
    can thus exist before its round, and a run that a signal ended has no round.  The view job_times gives each job with
    the commit of its round:

        SELECT configuration, name, seconds FROM job_times WHERE commit_id LIKE 'f2d951%' ORDER BY seconds DESC LIMIT 20

Tables
    rounds          one row for each round: its commits, its result, its wall time and its CPU time
    requests        the requests of a round, with the entry time and the result of each one
    configurations  the time of each configuration of a round, the sum of its slots and its wait for the first slot
    steps           the wall time of each step of a round, in the sequence of their ends
    notes           the lines of a round, by NOTE_KINDS: problems, flaky tests, ledgers and the others
    focus           the tests of a configuration that decided a red round
    memory_use      the summary of the memory of a round (assay.loop.memory_use)
    host_use        the idle time of the hosts of a round (assay.loop.balance)
    jobs            one row for each job of a run: its configuration, kind, name, host, times, memory and result.  The
                    times are in milliseconds, and the names are numbers of the table names, so a row stays small
    costs           the times and the memory of the last good run of each job, from which the next round takes the cost
                    of the job (job_costs()).  It stays small, and the jobs of old runs can go
    names           the text of each name of a job, of a configuration and of a host
    machines        one row for each host and each set of its facts (assay.loop.machine)
    run_machines    the row of machines of each host of a run.  A host can have more than one row, because a new kernel
                    or a different count of its CPUs gives a new one
    bench_runs      one row for each measurement of a suite of benches that no landing makes, such as `loop beside`: the
                    suite, the start, the whole commit of the measured code, the row of machines of its host, the
                    versions of the references, how the run held the host, and the digest of the program that measured.
                    A run names no gate run
    bench_rows      the numbers of each such measurement: a name, a kind and a unit, with the median, the least and the
                    most over its runs.  A number that is no time, such as the share of huge pages, is a row of its own
                    kind.  The view bench_values gives each number with its commit and its host
    core_times      the speed of one core of a host in one run of `loop bench` (assay.loop.core_times): the run, the
                    host, the CPU, the settings of its kernel, the clock, the time of an add and the time of a memory
                    read.  It tells of one machine, so it stays on this host and never goes into the tree of main
    memory_samples  the memory of a run in each second (assay.loop.memory_use)
    kills           the kills for lack of memory (assay.loop.gate)
    suite_rounds, suite_left_out, full_round, landings, landing_files
                    the state of the full rounds (assay.loop.suite)

Limits
    Each measurement stays: the rounds, the jobs and the memory samples of each run.  One run adds about 0.5 MB.  The
    tree of main also has the measurements of each landed round (assay.loop.metrics).  Only two kinds of rows go, and
    neither is a measurement (prune()).  The state of a round of the suite goes after KEPT_SUITE_RUNS later runs.  The
    cost of a job that did not run in KEPT_COST_RUNS runs goes, because the job can be gone.

Damage
    SQLite tells when a file is no database or has damaged pages.  A file with the version 0 has no table of SCHEMA, for
    example the empty file that sqlite3(1) makes for an absent name.  The process that finds such a file gives it a name
    with the suffix DAMAGED_SUFFIX, and the next writer starts an empty database.  The gate loses its history and no
    verdict: with no state of the full rounds, the next round is full.

    Each connection holds a shared lock on the file with LOCK_SUFFIX, and the change of the names needs that lock alone
    (_set_aside()).  So no process has the file open while its names change, and no old log of SQLite gets beside a new
    database.  While a different process has the damaged file open, the file keeps its name for a later finder.

Version
    A change of SCHEMA raises VERSION, and it must move the rows of a file with the earlier version.  A copy of the
    module refuses a file with a different version and does not change it.  A new table goes into ADDED_SCHEMA and keeps
    VERSION, because a copy that does not know the table reads and writes the others as before.  Each writer makes the
    tables of ADDED_SCHEMA that the file lacks.

`guard selftest tests.loop.test_database` does the test of the module.
"""

from __future__ import annotations

import contextlib
import fcntl
import os
import time
from collections.abc import Iterable, Iterator, Mapping, Sequence
from dataclasses import astuple, dataclass, fields
from pathlib import Path
from typing import TYPE_CHECKING, Any, NamedTuple

from assay.loop.machine import Machine

if TYPE_CHECKING:
    import sqlite3

FILE_NAME = "gate.sqlite"
DAMAGED_SUFFIX = ".damaged"
LOCK_SUFFIX = ".lock"
# The files that SQLite puts beside a database in the WAL mode.
SIDE_SUFFIXES = ("-wal", "-shm")
# The longest wait of a writer for a different writer, in seconds.
BUSY_S = 60.0
# The version of SCHEMA, which the file holds as its user_version.
VERSION = 1
# The runs that keep the state of a round of the suite, and the runs that keep the cost of a job (the limits).
KEPT_SUITE_RUNS = 500
KEPT_COST_RUNS = 2000
# The runs below a limit that one prune looks at.  Each round prunes, so a run leaves the file in one of those looks.
PRUNED_RUNS = 20
# The tables whose key or index starts with the number of the run.
RUN_TABLES = ("rounds", "jobs", "memory_samples", "suite_rounds")
# The kinds of a job: a test, a compile of a unit, and a compile of a fixture that must not compile.
TEST = "test"
COMPILE = "compile"
FIXTURE = "fixture"
# The result of a job of each kind that did its whole work.  The compiler gives the exit 1 when it refuses a fixture.
WHOLE_RESULTS = {TEST: "run", COMPILE: "exit 0", FIXTURE: "exit 1"}
# The lists of lines of a round, and the kind of each line in the table notes.
NOTE_KINDS = (
    "problems", "flaky", "built", "ledgers", "rows", "items", "raised", "lowered", "fixed", "holes", "admitted",
)  # fmt: skip
SCHEMA = """
CREATE TABLE rounds (
    id INTEGER PRIMARY KEY, run INTEGER NOT NULL, time TEXT NOT NULL, mode TEXT NOT NULL, lane INTEGER NOT NULL,
    base INTEGER NOT NULL, head TEXT NOT NULL, commit_id TEXT NOT NULL, final TEXT NOT NULL, landed INTEGER NOT NULL,
    round_kind TEXT NOT NULL, seconds REAL NOT NULL, cpu_seconds REAL NOT NULL, host_busy_pct REAL NOT NULL,
    host_cpus INTEGER NOT NULL, left_out INTEGER NOT NULL, logs TEXT NOT NULL) STRICT;
CREATE INDEX rounds_of_run ON rounds (run);
CREATE INDEX rounds_of_commit ON rounds (final);
CREATE TABLE requests (
    round INTEGER NOT NULL, position INTEGER NOT NULL, number INTEGER NOT NULL, queued TEXT NOT NULL,
    subject TEXT NOT NULL, result TEXT NOT NULL, PRIMARY KEY (round, position)) STRICT, WITHOUT ROWID;
CREATE TABLE configurations (
    round INTEGER NOT NULL, position INTEGER NOT NULL, name TEXT NOT NULL, seconds REAL, slot_seconds REAL,
    wait_seconds REAL, PRIMARY KEY (round, position)) STRICT, WITHOUT ROWID;
CREATE TABLE steps (
    round INTEGER NOT NULL, position INTEGER NOT NULL, name TEXT NOT NULL, seconds REAL NOT NULL,
    PRIMARY KEY (round, position)) STRICT, WITHOUT ROWID;
CREATE TABLE notes (
    round INTEGER NOT NULL, kind TEXT NOT NULL, position INTEGER NOT NULL, text TEXT NOT NULL,
    PRIMARY KEY (round, kind, position)) STRICT, WITHOUT ROWID;
CREATE TABLE focus (
    round INTEGER NOT NULL, position INTEGER NOT NULL, configuration TEXT NOT NULL, name TEXT NOT NULL,
    PRIMARY KEY (round, position)) STRICT, WITHOUT ROWID;
CREATE TABLE memory_use (
    round INTEGER PRIMARY KEY, limit_gb REAL NOT NULL, samples INTEGER NOT NULL, peak_second REAL NOT NULL,
    peak_process_gb REAL NOT NULL, mean_process_gb REAL NOT NULL, mean_reserved_gb REAL NOT NULL,
    most_reserved_gb REAL NOT NULL, start_outside_gb REAL NOT NULL, most_outside_gb REAL NOT NULL,
    most_budget_gb REAL NOT NULL, most_whole_gb REAL NOT NULL, some_s REAL NOT NULL, full_s REAL NOT NULL,
    high_events INTEGER NOT NULL) STRICT;
CREATE TABLE host_use (
    round INTEGER PRIMARY KEY, seconds REAL NOT NULL, idle_here_s REAL NOT NULL, idle_there_s REAL NOT NULL,
    misplaced_s REAL NOT NULL, cpus_here INTEGER NOT NULL, cpus_there INTEGER NOT NULL) STRICT;
CREATE TABLE names (id INTEGER PRIMARY KEY, name TEXT NOT NULL UNIQUE) STRICT;
CREATE TABLE jobs (
    run INTEGER NOT NULL, configuration INTEGER NOT NULL, kind TEXT NOT NULL, name INTEGER NOT NULL,
    attempt INTEGER NOT NULL, host INTEGER NOT NULL, wall_ms INTEGER NOT NULL, cpu_ms INTEGER, peak_kb INTEGER,
    result TEXT NOT NULL, PRIMARY KEY (run, configuration, kind, name, attempt)) STRICT, WITHOUT ROWID;
CREATE VIEW job_times AS
    SELECT rounds.final AS commit_id, rounds.landed, jobs.run, configuration.name AS configuration, jobs.kind,
        name.name, jobs.attempt, host.name AS host, jobs.wall_ms / 1000.0 AS seconds,
        jobs.cpu_ms / 1000.0 AS cpu_seconds, jobs.peak_kb / 1024.0 AS peak_mb, jobs.result
    FROM jobs JOIN names AS configuration ON configuration.id = jobs.configuration
    JOIN names AS name ON name.id = jobs.name JOIN names AS host ON host.id = jobs.host
    LEFT JOIN rounds ON rounds.run = jobs.run;
CREATE TABLE memory_samples (
    run INTEGER NOT NULL, second REAL NOT NULL, process_gb REAL NOT NULL, outside_gb REAL NOT NULL,
    budget_gb REAL NOT NULL, whole_gb REAL NOT NULL, reserved_gb REAL NOT NULL, slots INTEGER NOT NULL,
    some_s REAL NOT NULL, full_s REAL NOT NULL, high_events INTEGER NOT NULL,
    PRIMARY KEY (run, second)) STRICT, WITHOUT ROWID;
CREATE TABLE kills (
    id INTEGER PRIMARY KEY, run INTEGER NOT NULL, time TEXT NOT NULL, configuration TEXT NOT NULL,
    gb_per_job REAL NOT NULL, problem TEXT NOT NULL) STRICT;
CREATE TABLE suite_rounds (run INTEGER PRIMARY KEY, is_full INTEGER NOT NULL) STRICT;
CREATE TABLE suite_left_out (
    run INTEGER NOT NULL, name TEXT NOT NULL, PRIMARY KEY (run, name)) STRICT, WITHOUT ROWID;
CREATE TABLE full_round (
    id INTEGER PRIMARY KEY CHECK (id = 1), time TEXT NOT NULL, commit_id TEXT NOT NULL, host TEXT NOT NULL) STRICT;
CREATE TABLE landings (
    position INTEGER PRIMARY KEY, commit_id TEXT NOT NULL, subject TEXT NOT NULL, time TEXT NOT NULL) STRICT;
CREATE TABLE landing_files (
    landing INTEGER NOT NULL, kind TEXT NOT NULL, position INTEGER NOT NULL, name TEXT NOT NULL,
    PRIMARY KEY (landing, kind, position)) STRICT, WITHOUT ROWID;
"""
# The facts of a host with the type of their columns.  A new fact changes a table, so it raises VERSION.
FACT_TYPES = {fact.name: "INTEGER" if fact.type is int else "TEXT" for fact in fields(Machine)}
ADDED_SCHEMA = f"""
CREATE TABLE IF NOT EXISTS machines (
    id INTEGER PRIMARY KEY, {", ".join(f"{name} {kind} NOT NULL" for name, kind in FACT_TYPES.items())},
    UNIQUE ({", ".join(FACT_TYPES)})) STRICT;
CREATE TABLE IF NOT EXISTS run_machines (
    run INTEGER NOT NULL, host INTEGER NOT NULL, machine INTEGER NOT NULL,
    PRIMARY KEY (run, host)) STRICT, WITHOUT ROWID;
CREATE TABLE IF NOT EXISTS costs (
    configuration INTEGER NOT NULL, kind TEXT NOT NULL, name INTEGER NOT NULL, run INTEGER NOT NULL,
    wall_ms INTEGER NOT NULL, cpu_ms INTEGER NOT NULL, peak_kb INTEGER NOT NULL,
    PRIMARY KEY (configuration, kind, name)) STRICT, WITHOUT ROWID;
CREATE TABLE IF NOT EXISTS bench_runs (
    id INTEGER PRIMARY KEY, suite TEXT NOT NULL, time TEXT NOT NULL, kept TEXT NOT NULL, commit_id TEXT NOT NULL,
    program TEXT NOT NULL, machine INTEGER NOT NULL, versions TEXT NOT NULL, condition TEXT NOT NULL,
    UNIQUE (suite, time, commit_id)) STRICT;
CREATE TABLE IF NOT EXISTS bench_rows (
    bench_run INTEGER NOT NULL, name TEXT NOT NULL, kind TEXT NOT NULL, unit TEXT NOT NULL, median REAL NOT NULL,
    least REAL NOT NULL, most REAL NOT NULL, runs INTEGER NOT NULL,
    PRIMARY KEY (bench_run, name, kind)) STRICT, WITHOUT ROWID;
CREATE VIEW IF NOT EXISTS bench_values AS
    SELECT suite, time, commit_id, program, machines.host, machines.cpu_model, machines.cores, machines.kernel,
        versions, condition, name, kind, unit, median, least, most, runs
    FROM bench_rows JOIN bench_runs ON bench_runs.id = bench_rows.bench_run
    JOIN machines ON machines.id = bench_runs.machine;
CREATE TABLE IF NOT EXISTS core_times (
    id INTEGER PRIMARY KEY, time TEXT NOT NULL, run TEXT NOT NULL, host TEXT NOT NULL, cpu INTEGER NOT NULL,
    settings TEXT NOT NULL, clock_ghz REAL NOT NULL, add_ps REAL NOT NULL, memory_ns REAL NOT NULL) STRICT;
CREATE INDEX IF NOT EXISTS core_times_of_cpu ON core_times (host, cpu, id);
"""
BENCH_RUN_COLUMNS = ("suite", "time", "commit_id", "versions", "condition", "program")
BENCH_ROW_COLUMNS = ("name", "kind", "unit", "median", "least", "most", "runs")
CORE_TIME_COLUMNS = ("time", "run", "host", "cpu", "settings", "clock_ghz", "add_ps", "memory_ns")
# The letters of the whole name of a commit.
COMMIT_LETTERS = 40


class DatabaseError(OSError):
    """The database of the gate cannot be opened, read or written."""


class DamageError(DatabaseError):
    """The file has no table of SCHEMA (the damage)."""


@dataclass(frozen=True, slots=True)
class Job:
    """One job of a run: its kind, its name, the host that ran it, its wall seconds and its result.

    `cpu_seconds` and `peak_kb` are None for a job with no record of its cost.  `attempt` counts the earlier runs of the
    same job in one run of the gate.
    """

    kind: str
    name: str
    host: str
    seconds: float
    result: str
    cpu_seconds: float | None = None
    peak_kb: int | None = None
    attempt: int = 0

    @property
    def is_measure(self) -> bool:
        """Tell if the cost of the job holds for its next run.  A job with an error or a signal can end early."""
        has_cost = self.cpu_seconds is not None and self.peak_kb is not None
        return has_cost and self.result == WHOLE_RESULTS[self.kind]


@dataclass(frozen=True, slots=True)
class BenchRun:
    """One measurement of a suite of benches: one commit, in one hold of the host.

    Two sides of one comparison, such as main and a branch that run in turns, are two runs with the same `suite` and
    `time` and a different commit.

    Attributes:
        suite: The name of the suite, such as beside
        time: The start of the measurement in UTC, as ISO 8601 text
        commit_id: The whole name of the commit whose code the run measured
        versions: The name and the version of each reference, such as "jemalloc 5.4.0, mimalloc 3.7.0"
        condition: How the run held the host, such as "quiet host, other processes used 2 percent of its CPUs, 16 cells"
        program: The digest of the sources of the program that gave the numbers, or "" for a suite that has none.  The
            program can be of a different commit than the measured code, and a changed program changes the numbers too
    """

    suite: str
    time: str
    commit_id: str
    versions: str
    condition: str
    program: str = ""


class BenchRow(NamedTuple):
    """One number of a measurement: its name, its kind, its unit, and its median, least and most value over `runs`."""

    name: str
    kind: str
    unit: str
    median: float
    least: float
    most: float
    runs: int


class CoreTime(NamedTuple):
    """The speed of one core in one run: its clock, the time of an add in ps, and the time of a memory read in ns."""

    clock_ghz: float
    add_ps: float
    memory_ns: float


class Cost(NamedTuple):
    """The cost of the last good run of a job: its wall seconds, its CPU seconds and its peak memory in KiB."""

    seconds: float
    cpu_seconds: float
    peak_kb: int


def place_of(logs: Path) -> tuple[Path, int]:
    """Return the work directory and the number of a run from the folder of its logs, WORK/logs/run-NUMBER.

    A gate with no run of its own writes into WORK/logs, and the number is then 0.
    """
    number = logs.name.rpartition("-")[2]
    if number.isascii() and number.isdigit():
        return logs.parent.parent, int(number)
    return logs.parent, 0


def write_schema(connection: sqlite3.Connection) -> None:
    """Give an empty database each table of the gate and VERSION, in one transaction.

    Raises:
        sqlite3.Error: If a statement fails
    """
    connection.executescript(f"BEGIN;{SCHEMA}{ADDED_SCHEMA}PRAGMA user_version = {VERSION};COMMIT;")


def _make(path: Path) -> None:
    """Make the file with its empty tables, when it is not there.

    SQLite does not wait for a different process that also switches a new file to the WAL mode.  So the function makes
    the whole file under a name of its own, and link(2) then gives it the name of the database, or fails when a
    different process was first.  No process thus sees a file with no tables.
    """
    import sqlite3

    own = path.with_name(f".{path.name}.{os.getpid()}.{time.time_ns()}")
    try:
        with contextlib.closing(sqlite3.connect(own, autocommit=True)) as connection:
            connection.execute("PRAGMA journal_mode = WAL")
            write_schema(connection)
        with contextlib.suppress(FileExistsError):
            os.link(own, path)
    except OSError as problem:
        raise DatabaseError(f"the database {path} cannot be made: {problem}") from problem
    finally:
        for suffix in ("", *SIDE_SUFFIXES):
            Path(f"{own}{suffix}").unlink(missing_ok=True)


@contextlib.contextmanager
def _locked(path: Path, operation: int) -> Iterator[None]:
    """Hold the lock of a database for the block, with an operation of flock(2) (the damage).

    Raises:
        DatabaseError: If the lock file cannot be opened, or a different process holds the lock and `operation` does
            not wait
    """
    try:
        descriptor = os.open(f"{path}{LOCK_SUFFIX}", os.O_RDWR | os.O_CREAT | os.O_CLOEXEC, 0o644)
    except OSError as problem:
        raise DatabaseError(f"the lock of the database {path} cannot be opened: {problem}") from problem
    try:
        try:
            fcntl.flock(descriptor, operation)
        except OSError as problem:
            raise DatabaseError(f"a different process has the database {path} open: {problem}") from problem
        yield
    finally:
        os.close(descriptor)


def _connection(path: Path, is_writer: bool) -> sqlite3.Connection:
    """Open the file, which must be there."""
    import sqlite3

    mode = "rw" if is_writer else "ro"
    connection = sqlite3.connect(f"{path.absolute().as_uri()}?mode={mode}", timeout=BUSY_S, uri=True, autocommit=True)
    try:
        if is_writer:
            connection.execute("PRAGMA synchronous = NORMAL")
        found = connection.execute("PRAGMA user_version").fetchone()[0]
        if found == 0:
            raise DamageError("it has no table of the gate")
        if found != VERSION:
            raise DatabaseError(f"the database {path} has the version {found}, and this copy reads {VERSION}")
        if is_writer:
            connection.executescript(ADDED_SCHEMA)
    except BaseException:
        connection.close()
        raise
    return connection


def _is_damage(problem: sqlite3.Error | DamageError) -> bool:
    """Tell if an error says that the file is no database, has damaged pages or has no table."""
    import sqlite3

    if isinstance(problem, DamageError):
        return True
    return getattr(problem, "sqlite_errorcode", 0) & 0xFF in (sqlite3.SQLITE_CORRUPT, sqlite3.SQLITE_NOTADB)


def _set_aside(path: Path, inode: int) -> None:
    """Give the damaged file with a number of its inode a name with DAMAGED_SUFFIX and the time (the damage).

    The files beside it get their names first.  So a process that a signal ends between two names leaves the damaged
    file with no log, and never a log with no file.  A file that a different process already replaced stays, and so does
    a file that a different process has open.
    """
    mark = f"{DAMAGED_SUFFIX}-{time.time_ns()}"
    with contextlib.suppress(OSError), _locked(path, fcntl.LOCK_EX | fcntl.LOCK_NB):
        if path.stat().st_ino != inode:
            return
        for suffix in (*SIDE_SUFFIXES, ""):
            with contextlib.suppress(FileNotFoundError):
                os.rename(f"{path}{suffix}", f"{path}{mark}{suffix}")


@contextlib.contextmanager
def opened(work: Path, is_writer: bool = False) -> Iterator[sqlite3.Connection]:
    """Open the database of a work directory for the block, and close it at the end.

    A writer makes the file when it is absent.  A damaged file gets a different name, so the next writer starts an empty
    one (the damage).

    Raises:
        DatabaseError: If the file cannot be opened, or a statement of the block gives an error of SQLite
    """
    import sqlite3

    path = work / FILE_NAME
    if not is_writer and not path.exists():
        raise DatabaseError(f"the database {path} is not there")
    inode = 0
    try:
        with _locked(path, fcntl.LOCK_SH):
            if is_writer and not path.exists():
                _make(path)
            with contextlib.suppress(FileNotFoundError):
                inode = path.stat().st_ino
            with contextlib.closing(_connection(path, is_writer)) as connection:
                yield connection
    except (sqlite3.Error, DamageError) as problem:
        if _is_damage(problem):
            _set_aside(path, inode)
            raise DatabaseError(
                f"the database {path} is damaged ({problem}).  It gets a name with {DAMAGED_SUFFIX} when no process has "
                "it open, and the next write then starts an empty one"
            ) from problem
        raise DatabaseError(f"the database {path} gives an error: {problem}") from problem


@contextlib.contextmanager
def writing(work: Path) -> Iterator[sqlite3.Connection]:
    """Open the database for one transaction: each write of the block, or none of them when the block raises.

    Raises:
        DatabaseError: As opened()
    """
    with opened(work, is_writer=True) as connection:
        connection.execute("BEGIN IMMEDIATE")
        try:
            yield connection
        except BaseException:
            # SQLite ends the transaction itself after some errors, such as a full disk.
            if connection.in_transaction:
                connection.execute("ROLLBACK")
            raise
        connection.execute("COMMIT")


def _stored(value: Any) -> Any:
    """Return a value that SQLite can hold.

    The name of a file can have bytes that are not UTF-8, and Python holds each one as a lone surrogate.  SQLite refuses
    such a text, so the function writes the surrogate as an escape.
    """
    return value.encode("utf-8", "backslashreplace").decode() if isinstance(value, str) else value


def insert(connection: sqlite3.Connection, table: str, columns: Sequence[str], rows: Iterable[Sequence[Any]]) -> None:
    """Put rows into a table.  A row with the key of an earlier row replaces it."""
    marks = ", ".join("?" * len(columns))
    stored = (tuple(map(_stored, row)) for row in rows)
    connection.executemany(f"INSERT OR REPLACE INTO {table} ({', '.join(columns)}) VALUES ({marks})", stored)


# ── The rounds ─────────────────────────────────────────────────────────────


ROUND_COLUMNS = (
    "time", "mode", "lane", "base", "head", "final", "landed", "round_kind", "seconds", "cpu_seconds", "host_busy_pct",
    "host_cpus", "left_out", "logs",
)  # fmt: skip
ROUND_DEFAULTS = {
    "lane": 1, "round_kind": "", "cpu_seconds": 0.0, "host_busy_pct": 0.0, "host_cpus": 0, "left_out": 0,
}  # fmt: skip
REQUEST_COLUMNS = ("number", "queued", "subject", "result")
MEMORY_COLUMNS = (
    "limit_gb", "samples", "mean_process_gb", "mean_reserved_gb", "most_reserved_gb", "start_outside_gb",
    "most_outside_gb", "most_budget_gb", "most_whole_gb", "some_s", "full_s", "high_events",
)  # fmt: skip
HOST_COLUMNS = ("seconds", "idle_here_s", "idle_there_s", "misplaced_s", "cpus_here", "cpus_there")
CONFIGURATION_TIMES = ("step_seconds", "slot_seconds", "wait_seconds")


def add_rounds(work: Path, records: Sequence[Mapping[str, Any]]) -> None:
    """Write the record of each round, and prune the runs behind the limits.

    A record holds the names of ROUND_COLUMNS, `commit`, `requests`, `configurations`, CONFIGURATION_TIMES,
    `step_times`, `focus`, `memory`, `host_use` and NOTE_KINDS.  A record can leave out a name of ROUND_DEFAULTS and
    each list.

    Raises:
        DatabaseError: As opened()
    """
    with writing(work) as connection:
        for record in records:
            _add_round(connection, record)
        prune(connection, max((place_of(Path(record["logs"]))[1] for record in records), default=0))


def _add_round(connection: sqlite3.Connection, record: Mapping[str, Any]) -> None:
    """Write the rows of one round."""
    values = {**ROUND_DEFAULTS, **record}
    columns = ("run", "commit_id", *ROUND_COLUMNS)
    marks = ", ".join("?" * len(columns))
    row = (place_of(Path(values["logs"]))[1], values["commit"], *(values[name] for name in ROUND_COLUMNS))
    number = connection.execute(
        f"INSERT INTO rounds ({', '.join(columns)}) VALUES ({marks})", tuple(map(_stored, row))
    ).lastrowid
    requests = ((number, position, *(item.get(name, "") for name in REQUEST_COLUMNS))
                for position, item in enumerate(record.get("requests", ())))  # fmt: skip
    insert(connection, "requests", ("round", "position", *REQUEST_COLUMNS), requests)
    names = record.get("configurations", ())
    times = [[*record.get(name, ()), *[None] * len(names)][: len(names)] for name in CONFIGURATION_TIMES]
    insert(
        connection,
        "configurations",
        ("round", "position", "name", "seconds", "slot_seconds", "wait_seconds"),
        ((number, position, *row) for position, row in enumerate(zip(names, *times, strict=True))),
    )
    steps = ((number, position, name, seconds) for position, (name, seconds) in enumerate(record.get("step_times", ())))
    insert(connection, "steps", ("round", "position", "name", "seconds"), steps)
    notes = (
        (number, kind, position, text) for kind in NOTE_KINDS for position, text in enumerate(record.get(kind, ()))
    )
    insert(connection, "notes", ("round", "kind", "position", "text"), notes)
    pairs = [(item["configuration"], name) for item in record.get("focus", ()) for name in item["names"]]
    focus = ((number, position, *pair) for position, pair in enumerate(pairs))
    insert(connection, "focus", ("round", "position", "configuration", "name"), focus)
    if memory := record.get("memory"):
        peak = memory["peak"]
        row = (number, peak["second"], peak["process_gb"], *(memory.get(name, 0) for name in MEMORY_COLUMNS))
        insert(connection, "memory_use", ("round", "peak_second", "peak_process_gb", *MEMORY_COLUMNS), [row])
    if use := record.get("host_use"):
        insert(connection, "host_use", ("round", *HOST_COLUMNS), [(number, *(use[name] for name in HOST_COLUMNS))])


def newest_run(work: Path) -> int:
    """Return the highest number of a run in the database, or 0 with no run and for a database that does not read."""
    numbers = ", ".join(f"(SELECT coalesce(max(run), 0) FROM {table})" for table in RUN_TABLES)
    try:
        with opened(work) as connection:
            return int(connection.execute(f"SELECT max({numbers})").fetchone()[0])
    except DatabaseError:
        return 0


def prune(connection: sqlite3.Connection, newest: int) -> None:
    """Remove the state of the suite and the costs of the runs behind the limits of the newest run (the limits).

    A landing prunes when it writes its rounds, and each run when it tells its round (assay.loop.suite), because a
    preflight writes no round of a landing.  Complexity: linear in the rows of PRUNED_RUNS runs.
    """
    last = newest - KEPT_SUITE_RUNS
    for table in ("suite_rounds", "suite_left_out"):
        connection.execute(f"DELETE FROM {table} WHERE run BETWEEN ? AND ?", (last - PRUNED_RUNS, last))
    connection.execute("DELETE FROM costs WHERE run <= ?", (newest - KEPT_COST_RUNS,))


# ── The jobs ───────────────────────────────────────────────────────────────


JOB_COLUMNS = (
    "run", "configuration", "kind", "name", "attempt", "host", "wall_ms", "cpu_ms", "peak_kb", "result",
)  # fmt: skip
COST_COLUMNS = ("configuration", "kind", "name", "run", "wall_ms", "cpu_ms", "peak_kb")


def _milliseconds(seconds: float | None) -> int | None:
    """Return a time in whole milliseconds, which take less room in the file, or None for None."""
    return None if seconds is None else round(seconds * 1000)


def add_machines(logs: Path, machines: Sequence[Machine]) -> None:
    """Write the facts of each host of a run.  A host with the facts of an earlier run keeps its row.

    Raises:
        DatabaseError: As opened()
    """
    work, run = place_of(logs)
    columns, marks = ", ".join(FACT_TYPES), ", ".join("?" * len(FACT_TYPES))
    with writing(work) as connection:
        for machine in machines:
            facts = tuple(map(_stored, astuple(machine)))
            connection.execute(f"INSERT OR IGNORE INTO machines ({columns}) VALUES ({marks})", facts)
            connection.execute("INSERT OR IGNORE INTO names (name) VALUES (?)", (_stored(machine.host),))
            connection.execute(
                "INSERT OR REPLACE INTO run_machines (run, host, machine) SELECT ?, names.id, machines.id "
                f"FROM names JOIN machines ON machines.host = names.name WHERE ({columns}) = ({marks})",
                (run, *facts),
            )


def add_jobs(logs: Path, configuration: str, jobs: Sequence[Job]) -> None:
    """Write the jobs of one configuration of a run.

    Raises:
        DatabaseError: As opened()
    """
    work, run = place_of(logs)
    with writing(work) as connection:
        texts = {configuration, *(job.name for job in jobs), *(job.host for job in jobs)}
        connection.executemany("INSERT OR IGNORE INTO names (name) VALUES (?)", ((text,) for text in sorted(texts)))
        number = {name: key for key, name in connection.execute("SELECT id, name FROM names") if name in texts}
        rows = (
            (run, number[configuration], job.kind, number[job.name], job.attempt, number[job.host],
             _milliseconds(job.seconds), _milliseconds(job.cpu_seconds), job.peak_kb, job.result)
            for job in jobs
        )  # fmt: skip
        insert(connection, "jobs", JOB_COLUMNS, rows)
        costs = (
            (number[configuration], job.kind, number[job.name], run, _milliseconds(job.seconds),
             _milliseconds(job.cpu_seconds), job.peak_kb)
            for job in jobs if job.is_measure
        )  # fmt: skip
        insert(connection, "costs", COST_COLUMNS, costs)


def move_tests(logs: Path, configuration: str, tests: Sequence[tuple[str, int]], host: str) -> None:
    """Give the rows of some tests of a run, each one a name and an attempt, the host that ran them.

    The gate writes the rows of the tests at the end of their configuration, and the farm gives their hosts at the end
    of the round.

    Raises:
        DatabaseError: As opened()
    """
    work, run = place_of(logs)
    with writing(work) as connection:
        connection.execute("INSERT OR IGNORE INTO names (name) VALUES (?)", (host,))
        number = "(SELECT id FROM names WHERE name = ?)"
        connection.executemany(
            f"UPDATE jobs SET host = {number} WHERE run = ? AND configuration = {number} AND kind = ? "
            f"AND name = {number} AND attempt = ?",
            ((host, run, configuration, TEST, name, attempt) for name, attempt in tests),
        )


def job_costs(work: Path, *kinds: str) -> dict[tuple[str, str], Cost]:
    """Return the cost of the last good run of each job of some kinds, by its configuration and its name.

    Complexity: linear in the rows of the table costs.

    Raises:
        DatabaseError: As opened(), also for a database that no writer gave the table costs
    """
    query = (
        "SELECT configuration.name, name.name, wall_ms, cpu_ms, peak_kb FROM costs "
        "JOIN names AS configuration ON configuration.id = costs.configuration JOIN names AS name ON name.id = costs.name "
        f"WHERE kind IN ({', '.join('?' * len(kinds))})"
    )
    with opened(work) as connection:
        return {
            (configuration, name): Cost(wall_ms / 1000, cpu_ms / 1000, peak_kb)
            for configuration, name, wall_ms, cpu_ms, peak_kb in connection.execute(query, kinds)
        }


# ── The measurements of the benches ────────────────────────────────────────


def add_bench_run(work: Path, run: BenchRun, machine: Machine, rows: Sequence[BenchRow], kept: str) -> None:
    """Write one measurement of a suite of benches with its numbers.

    The repository holds these rows too (assay.loop.metrics), so no text of them names a tree, a path of a home
    directory, an address or a user.

    Args:
        work: The work directory of the gate
        run: The measurement
        machine: The facts of the host that measured
        rows: The numbers, with one row for each name and kind
        kept: The time of this call in UTC, as ISO 8601 text.  It decides which landing carries the rows

    Raises:
        DatabaseError: As opened(), or if the database holds a measurement with this suite, time and commit
        ValueError: If the commit is no whole name, or there is no row
    """
    if len(run.commit_id) != COMMIT_LETTERS or not rows:
        raise ValueError(f"a measurement has the whole name of a commit and one row or more: {run}")
    columns, marks = ", ".join(FACT_TYPES), ", ".join("?" * len(FACT_TYPES))
    facts = tuple(map(_stored, astuple(machine)))
    with writing(work) as connection:
        connection.execute(f"INSERT OR IGNORE INTO machines ({columns}) VALUES ({marks})", facts)
        number = connection.execute(
            f"INSERT INTO bench_runs (kept, machine, {', '.join(BENCH_RUN_COLUMNS)}) "
            f"SELECT ?, id, {', '.join('?' * len(BENCH_RUN_COLUMNS))} FROM machines WHERE ({columns}) = ({marks})",
            (kept, *map(_stored, astuple(run)), *facts),
        ).lastrowid
        insert(connection, "bench_rows", ("bench_run", *BENCH_ROW_COLUMNS), ((number, *row) for row in rows))


def last_core_times(work: Path, host: str, cpu: int, settings: str, count: int) -> list[CoreTime]:
    """Return the last `count` speeds of a core with some settings of the kernel, the newest one first.

    A work directory with no database, and a database with no such table, give none.  Complexity: linear in `count`, and
    in the rows of the core when fewer rows have these settings.

    Raises:
        DatabaseError: As opened()
    """
    if not (work / FILE_NAME).exists():
        return []
    with opened(work) as connection:
        if connection.execute("SELECT 1 FROM sqlite_schema WHERE name = 'core_times'").fetchone() is None:
            return []
        query = (
            "SELECT clock_ghz, add_ps, memory_ns FROM core_times WHERE host = ? AND cpu = ? AND settings = ? "
            "ORDER BY id DESC LIMIT ?"
        )
        found = connection.execute(query, (_stored(host), cpu, _stored(settings), count))
        return [CoreTime(*row) for row in found]


def add_core_times(
    work: Path, time_text: str, run: str, host: str, settings: str, times: Mapping[int, CoreTime]
) -> None:
    """Write the speed of each core of one run of `loop bench`.

    Args:
        work: The work directory of the gate
        time_text: The time of the run in UTC, as ISO 8601 text
        run: The name of the record of the run
        host: The name of the host
        settings: The settings of its kernel, as kernel_settings() of assay.loop.machine gives them
        times: The speed of each core, by the number of its CPU

    Raises:
        DatabaseError: As opened()
    """
    rows = ((time_text, run, host, cpu, settings, *found) for cpu, found in sorted(times.items()))
    with writing(work) as connection:
        insert(connection, "core_times", CORE_TIME_COLUMNS, rows)


# ── The kills for lack of memory ───────────────────────────────────────────


def add_kill(logs: Path, moment: str, configuration: str, gb_per_job: float, problem: str) -> None:
    """Write one kill for lack of memory: its time, its configuration, the memory of a job, and the first problem.

    Raises:
        DatabaseError: As opened()
    """
    work, run = place_of(logs)
    with writing(work) as connection:
        columns = ("run", "time", "configuration", "gb_per_job", "problem")
        insert(connection, "kills", columns, [(run, moment, configuration, gb_per_job, problem)])

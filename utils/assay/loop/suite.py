"""suite — when the configuration default of the landing gate runs each test, and what its other rounds leave out.

Kinds of a round
    changed  `loop test BUILD --own-passes`.  A test whose inputs are the
             inputs of its last pass in the build of the gate does not run.
             Each negative fixture, each test that reads the build and each
             test with an input that the gate does not know runs in each
             round (assay.loop.affected).
    full     `loop test BUILD --all`.  Each test runs.

Full round
    A round is full when:
      * It builds each configuration, as with --all-configurations, or a
        configuration on request, as with --v4 (Gate.full_reason() of
        assay.loop.gate).
      * The change touches a file of DECIDING_FILES.  The build of the gate
        runs the `loop test` of the change.  A defect there can skip each
        test, also its own self-test.  With --all, no code decides a skip.
      * FULL_LANDINGS requests landed since the last full round.
      * FULL_AGE_S passed since it.
      * The kernel, the processor or the Python of the host is a different
        one (host_facts()).
      * The gate holds no record of a full round that landed.
    A full round with no landing after it in its batch changes nothing, so the
    next round is full too.  A round again in one batch, such as the round of
    its accepted part, runs only the changed tests, because the round before
    it recorded each pass in the same build.  When it lands, a full round
    before it in the batch counts as the full round.  A test that was red in
    that full round ran again, so the landing holds a pass of each test.

Sight of a skip
    A skip is right when each input of the test is in its key.  The key of a
    test holds the files of its command, its clean environment, and what the
    trace of its last run saw (assay.loop.readset, assay.loop.tracer).  The
    key of a rule test holds the inputs that assay.loop.inputs derives.
    sight_cases() of assay.loop.affected plants a test for each input here
    that it can plant.  A skip sees a change of these inputs:
      * A file that the test opened, also when no file was there.  A file that
        appears at that path makes the test run.
      * The executable bit of a file that the test opened or ran.
      * The target of a symbolic link on the way to a file that the test
        opened or ran, or to a directory that it opened or entered.
      * The names in a directory that the test listed.
      * A program that the test ran, such as a tool of the host, and each
        library that the loader opened for it.
      * A file that a test of its DEPENDS writes, because the test then runs
        with that test.
      * A variable of the environment that the launcher gives to the test.
        The launcher keeps each other variable of the shell from the test, so
        such a variable changes no result.
    A skip does not see these inputs:
      * A path that the test only asks about, with stat, access or readlink.
        A test that opens a file only after such a question does not see that
        the file appears.
      * A file of a runtime root: /proc, /sys, /dev, /run, /tmp, /var/tmp and
        the root of the caches.
      * The clock, the load of the host and the network.
      * An open through io_uring, and a read through a descriptor that the
        test inherits.
    For these inputs, the full round is the proof.  It is no proof for these:
      * A header that takes the place of a different one on the include path
        of a unit.  Ninja knows only the old header and compiles nothing, so
        no kind of round finds it.  Only a clean build does.
      * A test that gives 0 because the host refused something, such as a test
        of perf events.  It counts as a pass until its inputs change.
      * A rare race.  A test that does not run gets no chance to fail.  In
        default, a test with threads runs when its inputs change and in a full
        round.  tsan and release-v3 run each executable test with --all for
        each change of a C++ file or of a build file (select() of
        assay.loop.gate), and no round of default changes that.

Holes
    A hole is a test that is red, also when it runs alone, and whose inputs
    are the inputs of its last pass (the mark `unchanged` of the plan of
    assay.loop.affected).  An input that the key does not hold changed, or the
    result of the test changes with no input.  A hole is no usual red test,
    because the change of the request need not be its cause.  The gate gives
    it a problem of its own.  hole_lines() names each landing since the last
    full round that left the test out, with the files that it changed.  The
    mark stays until the test passes or its inputs change, so a hole is a hole
    in each later round too.  The run of the base runs the test with --all, so
    a pass with the same inputs does not hide that the base is red too.  A
    test is never called a hole when a test of its DEPENDS runs too, because
    the plan cannot know what that test writes, and the run of the base still
    clears a request that is not the cause.

State
    The database of the gate (assay.loop.database) holds the time, the commit
    and the host of the last full round that landed.  It also holds each
    request that landed since then: its commit, its subject, the files that it
    changed, its time and the tests that its round left out.  The round of
    default writes what it left out under the number of its run.  The landing
    puts it into the state after the branch moved, in one transaction
    (note_landing()).  A state that does not read makes the next round full.

`guard selftest tests.loop.test_suite` does a test of the module.
"""

from __future__ import annotations

import os
import platform
from collections.abc import Collection, Sequence
from dataclasses import dataclass, replace
from datetime import datetime
from pathlib import Path
from typing import TYPE_CHECKING

from assay.loop import database

if TYPE_CHECKING:
    import sqlite3

# The two kinds of the names of a landing: the files that it changed, and the tests that its round left out (the state).
CHANGED = "changed"
LEFT_OUT = "left_out"
# The most landings and the longest time between two full rounds (the full round).
FULL_LANDINGS = 20
FULL_AGE_S = 24 * 3600.0
# The files whose code makes the key of a test, reads it or decides the skip (the full round).
DECIDING_FILES = frozenset(
    {
        "utils/assay/core/digests.py",
        "utils/assay/loop/affected.py",
        "utils/assay/loop/inputs.py",
        "utils/assay/loop/readset.py",
        "utils/assay/loop/teststep.py",
        "utils/assay/loop/tracer.py",
        "utils/assay/readers/ctest.py",
    }
)
# The files of a change that a line of a hole names, before the count of the others (the holes).
SHOWN_FILES = 12
CPU_FACTS = Path("/proc/cpuinfo")


@dataclass(frozen=True, slots=True)
class Round:
    """What a round of default did: if it ran each test, and the tests that it left out."""

    is_full: bool
    left_out: tuple[str, ...]

    @property
    def kind(self) -> str:
        """The kind of the round, as the record of the landing names it."""
        return "full" if self.is_full else "changed"


@dataclass(frozen=True, slots=True)
class Landing:
    """One request that landed, the files that it changed, its time and the tests that its round left out (the state).

    The landing gives the first three fields, and note_landing() adds the last two.
    """

    commit: str
    subject: str
    changed: tuple[str, ...]
    time: str = ""
    left_out: tuple[str, ...] = ()


@dataclass(frozen=True, slots=True)
class State:
    """The last full round that landed, and each landing after it (the state)."""

    time: str
    commit: str
    host: str
    landings: tuple[Landing, ...] = ()


def host_facts() -> str:
    """Return the facts of the host that can change a result and that no key holds: kernel, processor and Python."""
    try:
        lines = CPU_FACTS.read_text(encoding="utf-8", errors="replace").splitlines()
    except OSError:
        lines = []
    models = sorted({line.partition(":")[2].strip() for line in lines if line.startswith("model name")})
    return ", ".join((os.uname().release, *models, f"{os.cpu_count()} CPUs", f"Python {platform.python_version()}"))


def _names(connection: sqlite3.Connection, landing: int, kind: str) -> tuple[str, ...]:
    """Return the names of one kind of a landing, in their sequence."""
    query = "SELECT name FROM landing_files WHERE landing = ? AND kind = ? ORDER BY position"
    return tuple(name for (name,) in connection.execute(query, (landing, kind)))


def read_state(work: Path) -> State | None:
    """Return the state of the work directory, or None for no state and for a database that does not read."""
    try:
        with database.opened(work) as connection:
            row = connection.execute("SELECT time, commit_id, host FROM full_round").fetchone()
            if row is None:
                return None
            moment, tip, host = row
            if datetime.fromisoformat(moment).tzinfo is None:
                return None
            query = "SELECT position, commit_id, subject, time FROM landings ORDER BY position"
            landings = tuple(
                Landing(commit, subject, _names(connection, number, CHANGED), at, _names(connection, number, LEFT_OUT))
                for number, commit, subject, at in connection.execute(query).fetchall()
            )
            return State(moment, tip, host, landings)
    except OSError, ValueError:
        return None


def write_landings(connection: sqlite3.Connection, landings: Sequence[Landing]) -> None:
    """Add landings to the state, after those that it holds."""
    first = connection.execute("SELECT coalesce(max(position) + 1, 0) FROM landings").fetchone()[0]
    for number, item in enumerate(landings, first):
        row = (number, item.commit, item.subject, item.time)
        database.insert(connection, "landings", ("position", "commit_id", "subject", "time"), [row])
        for kind, names in ((CHANGED, item.changed), (LEFT_OUT, item.left_out)):
            rows = ((number, kind, position, name) for position, name in enumerate(names))
            database.insert(connection, "landing_files", ("landing", "kind", "position", "name"), rows)


def write_state(connection: sqlite3.Connection, state: State | None) -> None:
    """Replace the state in the transaction of the caller.  None removes it."""
    for table in ("full_round", "landings", "landing_files"):
        connection.execute(f"DELETE FROM {table}")
    if state is not None:
        row = (1, state.time, state.commit, state.host)
        database.insert(connection, "full_round", ("id", "time", "commit_id", "host"), [row])
        write_landings(connection, state.landings)


def due_reason(state: State | None, now: str, host: str) -> str:
    """Return why the next round must be full, or "" when it can run the changed tests only (the full round).

    Args:
        state: The state of the work directory
        now: The time of the call, as ISO 8601 text in UTC
        host: The facts of the host now (host_facts())
    """
    if state is None:
        return "the gate holds no record of a full round that landed"
    if len(state.landings) >= FULL_LANDINGS:
        return f"{len(state.landings)} requests landed since the last full round"
    age_s = (datetime.fromisoformat(now) - datetime.fromisoformat(state.time)).total_seconds()
    if not 0 <= age_s < FULL_AGE_S:
        return f"the last full round landed at {state.time}, and the next one is due after {FULL_AGE_S / 3600:g} hours"
    if state.host != host:
        return f"the host changed since the last full round, from {state.host} to {host}"
    return ""


def write_round(logs: Path, held: Round) -> None:
    """Write the round of a run, which the folder of its logs names, and prune the runs behind the limits.

    Raises:
        OSError: If the database cannot be written
    """
    work, run = database.place_of(logs)
    with database.writing(work) as connection:
        connection.execute("DELETE FROM suite_left_out WHERE run = ?", (run,))
        database.insert(connection, "suite_rounds", ("run", "is_full"), [(run, held.is_full)])
        database.insert(connection, "suite_left_out", ("run", "name"), ((run, name) for name in held.left_out))
        database.prune(connection, run)


def read_round(logs: Path) -> Round | None:
    """Return the round of a run, or None when the run wrote none or the database does not read."""
    work, run = database.place_of(logs)
    try:
        with database.opened(work) as connection:
            row = connection.execute("SELECT is_full FROM suite_rounds WHERE run = ?", (run,)).fetchone()
            names = connection.execute("SELECT name FROM suite_left_out WHERE run = ? ORDER BY name", (run,))
            return None if row is None else Round(bool(row[0]), tuple(name for (name,) in names))
    except OSError:
        return None


def note_landing(
    work: Path, logs: Path, landed: Sequence[Landing], now: str, host: str, earlier: Sequence[Path] = ()
) -> str:
    """Put the round of a landed run into the state, and return the line of a problem, or "" (the state).

    A full round makes a state with no landing, also when it is an earlier round of the batch (the full round).  Each
    other round adds its landings.  With no state, such a round writes nothing, so the next round is full.  A run with
    no row of its round removes the state, because nobody knows what it left out, and the next round is then full too.

    Args:
        work: The work directory of the gate
        logs: The directory of the logs of the run
        landed: Each request of the run that landed, from the first.  The last one gives the commit of the branch
        now: The time of the landing, as ISO 8601 text in UTC
        host: The facts of the host (host_facts())
        earlier: The directory of the logs of each earlier run of the batch
    """
    held = read_round(logs)
    is_full = any(found is not None and found.is_full for found in (held, *map(read_round, earlier)))
    try:
        with database.writing(work) as connection:
            if held is None:
                write_state(connection, None)
                return f"the run {logs.name} does not tell which tests it left out, so the next round is full"
            if is_full:
                write_state(connection, State(now, landed[-1].commit, host))
            elif connection.execute("SELECT 1 FROM full_round").fetchone() is not None:
                write_landings(connection, [replace(item, time=now, left_out=held.left_out) for item in landed])
    except OSError as problem:
        return f"the state of the full rounds cannot be written: {problem}"
    return ""


def files_text(files: Sequence[str]) -> str:
    """Return the first files of a change and the count of the others."""
    rest = len(files) - SHOWN_FILES
    return " ".join(files[:SHOWN_FILES]) + (f" and {rest} more" if rest > 0 else "")


def hole_lines(state: State | None, holes: Collection[str], changed: Sequence[str]) -> list[str]:
    """Return the lines of the holes of a round: each test, and each landing that left it out (the holes).

    Args:
        state: The state of the work directory, or None when no landing can have left a test out
        holes: The tests that are red alone too with the inputs of their last pass
        changed: The files that the change of the round changes
    """
    lines: list[str] = []
    for name in sorted(holes):
        lines.append(
            f"{name} is a hole and no usual red test.  It is red, and each input of its key is the same as at its last "
            f"pass.  An input that the key does not hold changed, or the result changes with no input"
        )
        lines.append(f"  the key of {name} sees no change in the files of this round: {files_text(changed)}")
        lines += [
            f"  {item.commit[:9]} left {name} out ({item.subject}), and it changed {files_text(item.changed)}"
            for item in (state.landings if state is not None else ())
            if name in item.left_out
        ]
    return lines

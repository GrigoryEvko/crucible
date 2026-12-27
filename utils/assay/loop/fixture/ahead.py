"""ahead — compile the fixtures of a build beside its build, so that each test of a fixture takes a stored result.

usage: loop ahead BUILD_DIR
       loop ahead BUILD_DIR --wait

Reason
    A negative fixture reads the headers and the plugin of its build, and no output of the build.  But its test runs
    after the build, because one run of `loop test` starts each test.  In a full round of the gate on two hosts on
    2026-12-26, the first of 5,920 fixtures started 80 s after the end of the build.  At that time the second host had
    no work for one half of its CPUs.

Run
    The gate starts this command beside the build of its first configuration, when a farm gives each compile its place
    (assay.loop.farm).  The command compiles each fixture as its test does (compiled_fixture() of
    assay.loop.fixture.store), and the store keeps each result.  The test then takes the result from the store, and
    it judges it.  This command judges nothing, and its exit tells nothing of a fixture.

    A result of the store counts only while each input of the compile is the same.  So a fixture that compiled ahead
    of a change compiles again in its test, and a stop of this command costs only time.

    The store keeps no result when an input changed after the start of the compile or shortly before it, and the names
    in a search directory are an input too.  The setup of the build writes into such directories at the time of the
    first compiles here.  On 2026-12-26, two long fixtures lost their results that way in a round on one host, and
    they compiled again after the build for 70 s and 85 s.  So a compile whose result the store refuses runs one more
    time here.  The output names each fixture that compiled two times, and each one whose second result the store
    refuses too, with the reason.

Wait
    The command holds the lock LOCK_FILE of the build until its last fixture ends.  With --wait it only waits for that
    lock.  `loop test` runs the form with --wait before the tests of the fixtures, so no fixture compiles two times,
    and its other tests do not wait (assay.loop.affected).

Places
    WORKERS fixtures go on at one time.  A driver waits for its compile most of the time, and the desk gives the place
    of the compile (assay.loop.desk).  So a driver takes no slot of the pool, and it lends none.  Only the compile gets
    the low priority of the desk, because the work of the driver before and after it feeds the second host.  On
    2026-12-26, one half of the CPUs of that host had no work while the drivers waited for a CPU here.

Workers
    Most rounds of the gate compile no fixture, and each result then comes from the store.  Such a result costs about
    20 ms of CPU.  One process that forks a child for each of 5,920 fixtures needs 17 s for the forks alone on a host
    with no other work (2026-12-27), and 48 s to 81 s in a round.  So the command starts WORKERS workers, and each one
    takes the next fixture from a shared list until the list is empty.

    A process does at most one compile.  The peak memory of a compile is the largest peak of all the children of its
    process, and a compile leaves the process with a low priority and a CPU limit (run_compile() of
    assay.loop.fixture.store).  So a worker forks a server, and the server takes the fixtures.  The server ends after
    its first compile, and the worker then forks the next one.  A round with no compile forks two processes for each
    worker, and none for a fixture.

Shared list
    The workers share one open file with the numbers of the fixtures, and its position.  A read of a file that open(2)
    gave moves the position in one step for all the processes, so each number goes to one server.  A temporary file is
    such a file.  A file of memfd_create(2) is not: on 2026-12-27, 336 processes took 5,979 numbers from a list of
    5,920.

    A second shared file gets one line for each fixture that ended.  A fixture with no line lost its process.

Order
    The fixture with the longest compile starts first, because a long one at the end keeps each other test waiting.
    The command writes the CPU time of each compile to COSTS_FILE for the next run.  A fixture with no such time comes
    before the others.
"""

import contextlib
import fcntl
import functools
import json
import math
import os
import sys
import tempfile
import traceback
from collections.abc import Iterator, Sequence
from pathlib import Path
from typing import IO, NamedTuple

from assay.core import jobserver, proc
from assay.core import meter as cost_meter
from assay.core import report as check_report
from assay.core.exit import ExitCode
from assay.core.paths import LOOP
from assay.loop import affected
from assay.loop.fixture import store
from assay.readers import ctest as ctest_reader

PROGRAM = "loop ahead"
WAIT_OPTION = "--wait"
LOCK_FILE = Path(affected.STATE_DIRECTORY) / "ahead.lock"
COSTS_FILE = Path(affected.STATE_DIRECTORY) / "ahead-costs.txt"
# The fixtures at one time (the places).  One and a half for each CPU keep two hosts busy, because the driver of a
# fixture works before and after its compile.
WORKERS = math.ceil(proc.DEFAULT_JOBS * 1.5)
# The bytes of one number of the shared list.
NUMBER_BYTES = 4
# The problems that the output names, and the last characters of the text of each one.
SHOWN_PROBLEMS = 10
SHOWN_TEXT = 500


class End(NamedTuple):
    """The end of one fixture: its status, the text of a problem, the CPU time of its compile, and if it ran now.

    The time is None for a fixture with no result.  `is_compiled` is True when this process ran a compile, also one
    that failed, and False for a result of the store.  `refusal` is the reason of the store to refuse the result of the
    first compile, or "" for a fixture with no second compile.
    """

    status: int
    text: str
    cpu_s: float | None
    is_compiled: bool
    refusal: str = ""


class Work:
    """The fixtures of one run, and the two files that its processes share (the shared list)."""

    def __init__(
        self, fixtures: Sequence[tuple[ctest_reader.TestEntry, list[str]]], numbers: IO[bytes], ended: IO[bytes]
    ) -> None:
        """Write the number of each fixture into the empty file `numbers`, in the sequence of the fixtures.

        The empty file `ended` gets the ends.

        Raises:
            OSError: If the list cannot be written
        """
        self.fixtures = fixtures
        self.numbers = numbers
        self.ended = ended
        numbers.write(b"".join(number.to_bytes(NUMBER_BYTES) for number in range(len(fixtures))))
        numbers.seek(0)

    def take(self) -> int | None:
        """Return the number of the next fixture, or None when the list is empty."""
        word = os.read(self.numbers.fileno(), NUMBER_BYTES)
        return int.from_bytes(word) if word else None

    def is_empty(self) -> bool:
        """Tell if each number has a process."""
        return os.lseek(self.numbers.fileno(), 0, os.SEEK_CUR) >= len(self.fixtures) * NUMBER_BYTES

    def note(self, number: int, end: End) -> None:
        """Write the end of a fixture in one write, which keeps the lines of the processes apart."""
        os.write(self.ended.fileno(), f"{json.dumps([number, *end])}\n".encode())

    def ends(self) -> dict[int, End]:
        """Return the end of each fixture that has one, by its number.  Call it after the end of the workers."""
        self.ended.seek(0)
        return {number: End(*words) for number, *words in map(json.loads, self.ended)}


class Places:
    """Slots with no limit for proc.forked(): each action starts at once."""

    def try_take(self) -> int:
        """Return a slot."""
        return 0

    def give(self, slot: int) -> None:
        """Take a slot back."""

    def fileno(self) -> int:
        """Return no descriptor, because no action waits for a slot."""
        return -1


@contextlib.contextmanager
def locked(build_dir: Path) -> Iterator[None]:
    """Hold the lock of the fixtures of a build for the block, and wait while a different process holds it (the wait)."""
    path = build_dir / LOCK_FILE
    path.parent.mkdir(exist_ok=True)
    with open(path, "a") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        yield


def is_running(build_dir: Path) -> bool:
    """Tell if a different process compiles the fixtures of a build now (the wait)."""
    try:
        with open(build_dir / LOCK_FILE, "a") as lock:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except BlockingIOError:
        return True
    except OSError:
        return False
    return False


def wait_command(build_dir: Path) -> list[str]:
    """Return the command that ends when no process compiles the fixtures of a build (the wait)."""
    return [sys.executable, str(LOOP), "ahead", str(build_dir), WAIT_OPTION]


def read_costs(path: Path) -> dict[str, float]:
    """Return the CPU seconds of each fixture of the last run, and nothing for a line that does not read (the order)."""
    costs: dict[str, float] = {}
    with contextlib.suppress(OSError):
        for line in path.read_text(encoding="utf-8").splitlines():
            name, _, seconds = line.partition(" ")
            with contextlib.suppress(ValueError):
                costs[name] = float(seconds)
    return costs


def in_order(
    tests: Sequence[ctest_reader.TestEntry], costs: dict[str, float]
) -> list[tuple[ctest_reader.TestEntry, list[str]]]:
    """Return each fixture with the words of its driver, the longest compile first (the order).

    Complexity: O(n log n) for n tests.
    """
    found: list[tuple[ctest_reader.TestEntry, list[str]]] = []
    for test in tests:
        at = next((i for i in range(len(test.command)) if affected.is_fixture(test.command[i : i + 2])), None)
        parsed = None if at is None else store.fixture_arguments(list(test.command[at + 2 :]))
        if parsed is not None:
            found.append((test, parsed[1]))
    return sorted(found, key=lambda item: -costs.get(item[0].name, math.inf))


@contextlib.contextmanager
def environment_of(test: ctest_reader.TestEntry) -> Iterator[None]:
    """Hold the variables of a test in the environment for the block, and then give each variable its value again."""
    saved = dict(os.environ)
    for word in test.words_of("ENVIRONMENT"):
        name, _, value = word.partition("=")
        os.environ[name] = value
    try:
        yield
    finally:
        os.environ.clear()
        os.environ.update(saved)


def compile_one(test: ctest_reader.TestEntry, words: Sequence[str]) -> End:
    """Compile one fixture in the environment of its test, or take its result from the store, and return its end.

    `words` are the words of the driver: the build directory, the source, the name and the regexes.  The status is
    MISSING_INPUT for a fixture with no compile command, FINDINGS when the store refuses two results (the run), and
    TOOL_FAILED after an exception.
    """
    build_dir, source, fixture_name = Path(words[0]).resolve(), Path(words[1]).resolve(), words[2]
    refusal = ""
    with environment_of(test):
        try:
            compiled = store.compiled_fixture(build_dir, source, fixture_name)
            if compiled is not None and (refusal := compiled[0].refusal):
                compiled = store.compiled_fixture(build_dir, source, fixture_name)
        except Exception:  # noqa: BLE001
            return End(ExitCode.TOOL_FAILED, traceback.format_exc(), None, is_compiled=True, refusal=refusal)
    if compiled is None:
        return End(ExitCode.MISSING_INPUT, "the build has no compile command for the source", None, is_compiled=False)
    result, is_stored, _ = compiled
    status = ExitCode.FINDINGS if result.refusal else ExitCode.OK
    return End(status, result.refusal, result.user_s + result.system_s, not is_stored, refusal)


def serve(work: Work) -> int:
    """Take fixtures from the list until it is empty, or until this process ran a compile (the workers)."""
    while (number := work.take()) is not None:
        end = compile_one(*work.fixtures[number])
        work.note(number, end)
        if end.is_compiled:
            break
    return ExitCode.OK


def run_servers(work: Work) -> int:
    """Run one server after another until the list is empty (the workers).

    A signal can end a server, and the next one then goes on.  A server that raises ends its worker, so a server that
    can take no fixture does not start again and again.
    """
    while not work.is_empty():
        server = proc.forked([functools.partial(serve, work)], Places())[0]
        if server.status > ExitCode.OK:
            check_report.write_line(proc.decoded(server.output)[-SHOWN_TEXT:])
            return ExitCode.TOOL_FAILED
    return ExitCode.OK


def compile_each(build_dir: Path, tests: Sequence[ctest_reader.TestEntry], workers: int = WORKERS) -> int:
    """Compile each fixture of some tests, or take its stored result, and return the count of those with a problem.

    Complexity: two forks for each of the `workers`, and one for each compile.

    Raises:
        OSError: If a shared file or a process cannot be made, or the costs cannot be written
    """
    path = build_dir / COSTS_FILE
    fixtures = in_order(tests, read_costs(path))
    # The workers hold no slot of the pool, so they must not lend one (the places).
    os.environ.pop(jobserver.VARIABLE, None)
    os.environ.pop(cost_meter.TEST_JOBSERVER_ENV, None)
    with tempfile.TemporaryFile() as numbers, tempfile.TemporaryFile() as ended:
        work = Work(fixtures, numbers, ended)
        done = proc.forked([functools.partial(run_servers, work)] * min(workers, len(fixtures)), Places())
        ends = work.ends()
    lost = End(ExitCode.TOOL_FAILED, "its process ended with no result", None, is_compiled=False)
    named = [(test.name, words[2], ends.get(number, lost)) for number, (test, words) in enumerate(fixtures)]
    costs = [f"{fixture_name} {end.cpu_s:.1f}\n" for _, fixture_name, end in named if end.cpu_s is not None]
    path.write_text("".join(costs), encoding="utf-8")
    problems = [
        f"a worker ends with {end.status}: {proc.decoded(end.output)[-SHOWN_TEXT:]}"
        for end in done
        if end.status != ExitCode.OK
    ]
    failed = [(name, end) for name, _, end in named if end.status != ExitCode.OK]
    problems += [f"{name} ends with {end.status}: {end.text[-SHOWN_TEXT:]}" for name, end in failed]
    again = [f"{name} compiled two times: {end.refusal[-SHOWN_TEXT:]}" for name, _, end in named if end.refusal]
    for line in (*problems[:SHOWN_PROBLEMS], *again[:SHOWN_PROBLEMS]):
        check_report.write_line(f"{PROGRAM}: {line}")
    compiled = sum(end.is_compiled for _, _, end in named)
    check_report.write_line(
        f"{PROGRAM}: {len(fixtures)} fixtures, {compiled} of them compiled now, {len(failed)} with a problem"
    )
    return len(failed)


def main(argv: list[str]) -> int:
    """Compile each fixture of a build, or wait for the process that does it.

    Args:
        argv: The words after `loop ahead`

    Returns:
        0, also after a problem of a fixture, because the test of the fixture judges it.  2 on a usage error, and 3
        when the tests of the build cannot be read
    """
    is_wait = argv[1:] == [WAIT_OPTION]
    if not argv or (len(argv) > 1 and not is_wait) or argv[0].startswith("-"):
        check_report.write_line(f"usage: {PROGRAM} BUILD_DIR [{WAIT_OPTION}]", is_error=True)
        return ExitCode.USAGE
    build_dir = Path(argv[0]).resolve()
    with locked(build_dir):
        if is_wait:
            return ExitCode.OK
        try:
            compile_each(build_dir, affected.list_tests(build_dir))
        except (affected.RunnerError, OSError) as problem:
            check_report.write_line(f"{PROGRAM}: {problem}", is_error=True)
            return ExitCode.MISSING_INPUT
    return ExitCode.OK

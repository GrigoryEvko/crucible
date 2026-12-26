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
    time here.  The output names each fixture whose second result the store refuses too, with the reason.

Wait
    The command holds the lock LOCK_FILE of the build until its last fixture ends.  With --wait it only waits for that
    lock.  `loop test` runs the form with --wait before the tests of the fixtures, so no fixture compiles two times,
    and its other tests do not wait (assay.loop.affected).

Places
    Each fixture gets a child of its own, with WORKERS children at one time.  A child waits for its compile most of
    the time, and the desk gives the place of the compile (assay.loop.desk).  So a child takes no slot of the pool, and
    it lends none.  Only the compile gets the low priority of the desk, because the work of the driver before and after
    it feeds the second host.  On 2026-12-26, one half of the CPUs of that host had no work while the drivers waited for
    a CPU here.

Order
    The fixture with the longest compile starts first, because a long one at the end keeps each other test waiting.
    The command writes the CPU time of each compile to COSTS_FILE for the next run.  A fixture with no such time comes
    before the others.
"""

import contextlib
import fcntl
import functools
import math
import os
import sys
from collections.abc import Iterator, Sequence
from pathlib import Path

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
# The children at one time (the places).  One and a half for each CPU keep two hosts busy, because the driver of a
# fixture works before and after its compile.
WORKERS = min(math.ceil(proc.DEFAULT_JOBS * 1.5), jobserver.MAX_JOBS)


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


def compile_one(test: ctest_reader.TestEntry, words: Sequence[str], costs: int) -> int:
    """Compile one fixture in the environment of its test, and append its CPU time to the open file `costs`.

    `words` are the words of the driver: the build directory, the source, the name and the regexes.  The exit is
    MISSING_INPUT for a fixture with no compile command, and FINDINGS when the store refuses two results (the run).
    """
    for word in test.words_of("ENVIRONMENT"):
        name, _, value = word.partition("=")
        os.environ[name] = value
    build_dir, source, fixture_name = Path(words[0]).resolve(), Path(words[1]).resolve(), words[2]
    compiled = store.compiled_fixture(build_dir, source, fixture_name)
    if compiled is not None and compiled[0].refusal:
        compiled = store.compiled_fixture(build_dir, source, fixture_name)
    if compiled is None:
        return ExitCode.MISSING_INPUT
    result = compiled[0]
    # One write of a short line to a file with O_APPEND keeps the lines of the children apart.
    os.write(costs, f"{words[2]} {result.user_s + result.system_s:.1f}\n".encode())
    return ExitCode.FINDINGS if result.refusal else ExitCode.OK


def compile_each(build_dir: Path, tests: Sequence[ctest_reader.TestEntry], workers: int = WORKERS) -> int:
    """Compile each fixture of some tests in a child of its own, and return the count of those with a problem.

    Complexity: one child for each fixture, with at most `workers` of them at one time.

    Raises:
        JobserverError: If the FIFO of the children cannot be made
    """
    path = build_dir / COSTS_FILE
    fixtures = in_order(tests, read_costs(path))
    # The children hold no slot of the pool, so they must not lend one (the places).
    os.environ.pop(jobserver.VARIABLE, None)
    os.environ.pop(cost_meter.TEST_JOBSERVER_ENV, None)
    costs = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_TRUNC | os.O_APPEND | os.O_CLOEXEC)
    try:
        with jobserver.serving(workers) as server, jobserver.connected(server.path) as client:
            actions = [functools.partial(compile_one, test, words, costs) for test, words in fixtures]
            ends = proc.forked(actions, client)
    finally:
        os.close(costs)
    failed = [(test.name, end) for (test, _), end in zip(fixtures, ends, strict=True) if end.status != ExitCode.OK]
    for name, end in failed[:10]:
        check_report.write_line(f"{PROGRAM}: {name} ends with {end.status}: {proc.decoded(end.output)[-500:]}")
    check_report.write_line(f"{PROGRAM}: {len(fixtures)} fixtures compiled, {len(failed)} with a problem")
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
        except (affected.RunnerError, jobserver.JobserverError) as problem:
            check_report.write_line(f"{PROGRAM}: {problem}", is_error=True)
            return ExitCode.MISSING_INPUT
    return ExitCode.OK

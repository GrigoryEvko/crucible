"""The test of the compile of the fixtures beside a build (assay.loop.fixture.ahead).

`guard selftest tests.loop.test_ahead` runs the test.  Each case writes one line.  Exit 0 when each case holds, else 1.
"""

import functools
import os
import signal
import tempfile
import threading
from collections.abc import Callable, Sequence
from pathlib import Path
from unittest import mock

from assay.core import jobserver, paths, proc, testing
from assay.core import meter as cost_meter
from assay.core.exit import ExitCode
from assay.loop import affected, gate
from assay.loop.fixture import ahead, store
from assay.readers import ctest as ctest_reader

# The numbers of the shared list and the processes that take them at the same time (the case of the list).
LISTED = 4000
TAKERS = 16


def planted_fixture(build: Path, name: str) -> ctest_reader.TestEntry:
    """Return the test of a fixture with one variable in its environment."""
    words = ("python3", "-S", str(paths.LOOP), "fixture", str(build), f"/s/{name}.cpp", name, "one", "two")
    return ctest_reader.TestEntry(name, words, {"ENVIRONMENT": ("PLANTED_MARK=a=b",)})


def order_cases(expect: testing.Expect) -> None:
    """Hold the order: a fixture with no known cost first, then the longest compile, and no test that is no fixture."""
    build = Path("/b")
    tests = [planted_fixture(build, name) for name in ("short", "long", "new")]
    others = [ctest_reader.TestEntry("other", ("/b/other", "fixture")), ctest_reader.TestEntry("none", ())]
    found = ahead.in_order([*others, *tests], {"short": 1.0, "long": 9.0})
    expect("the longest compile goes first", [test.name for test, _ in found] == ["new", "long", "short"])
    words = [str(build), "/s/new.cpp", "new", "one", "two"]
    expect("the words of the driver start with the build", found[0][1] == words)
    with tempfile.TemporaryDirectory(prefix="ahead-") as work_text:
        path = Path(work_text) / "costs"
        expect("no file gives no cost", ahead.read_costs(path) == {})
        path.write_text("one 2.5\ndamaged\ntwo x\nthree 4\n", encoding="utf-8")
        expect("a line that does not read gives no cost", ahead.read_costs(path) == {"one": 2.5, "three": 4.0})


def lock_cases(expect: testing.Expect) -> None:
    """Hold the wait: it ends when the process that compiles the fixtures ends."""
    with tempfile.TemporaryDirectory(prefix="ahead-") as work_text:
        build = Path(work_text)
        expect("a build with no lock file has no such process", not ahead.is_running(build))
        ended: list[int] = []
        waiter = threading.Thread(target=lambda: ended.append(ahead.main([str(build), ahead.WAIT_OPTION])))
        with ahead.locked(build):
            expect("the holder of the lock is such a process", ahead.is_running(build))
            waiter.start()
            waiter.join(0.2)
            expect("the wait goes on while the lock is held", ended == [])
        waiter.join(testing.WAIT_LIMIT_S)
        expect("the wait ends with 0 after it", ended == [ExitCode.OK] and not ahead.is_running(build))
        status, _ = testing.captured(lambda: ahead.main([str(build), "--other"]))
        expect("a word that is no option is a usage error", status == ExitCode.USAGE)


def compile_cases(expect: testing.Expect) -> None:
    """Hold the compile of each fixture: its environment, its cost, and a problem of one fixture."""

    def compiled(build: Path, source: Path, name: str) -> tuple[store.CompileResult, bool, None] | None:
        """Write a mark with the environment of the driver, and give a result, an error or no compile command."""
        slots = [os.environ.get(each, "none") for each in (jobserver.VARIABLE, cost_meter.TEST_JOBSERVER_ENV)]
        text = " ".join([os.environ.get("PLANTED_MARK", ""), *slots, str(source)])
        (build / f"{name}.mark").write_text(text, encoding="utf-8")
        if name == "raises":
            raise ValueError("a planted error")
        return None if name == "absent" else (store.CompileResult(1, "", 2.0, 0.5, None), False, None)

    names = ("good", "raises", "absent", "last")
    with (
        tempfile.TemporaryDirectory(prefix="ahead-") as work_text,
        testing.environment_variable(jobserver.VARIABLE, "--jobserver-auth=fifo:/none"),
        testing.environment_variable(cost_meter.TEST_JOBSERVER_ENV, "/none"),
        mock.patch.object(store, "compiled_fixture", compiled),
    ):
        build = Path(work_text)
        (build / ahead.COSTS_FILE).parent.mkdir()
        tests = [planted_fixture(build, name) for name in names]
        failed, printed = testing.captured(lambda: ahead.compile_each(build, tests, workers=2))
        marks = {name: (build / f"{name}.mark").read_text(encoding="utf-8") for name in names}
        costs = ahead.read_costs(build / ahead.COSTS_FILE)
    expect("each fixture compiles, also after a problem of another one", failed == 2 and len(marks) == 4)
    expect("a driver has the environment of the test, and no jobserver", marks["good"] == "a=b none none /s/good.cpp")
    expect("the next run knows the cost of each compile", costs == {"good": 2.5, "last": 2.5})
    expect("the output names each problem", "raises ends with" in printed and "a planted error" in printed)
    expect("the output counts the compiles", "4 fixtures, 3 of them compiled now, 2 with a problem" in printed)


def list_cases(expect: testing.Expect) -> None:
    """Hold the shared list: many processes take each number one time, and the ends of all the fixtures come back."""
    fixtures = ahead.in_order([planted_fixture(Path("/b"), f"n{number}") for number in range(LISTED)], {})

    def drain(work: ahead.Work) -> int:
        """Take numbers until the list is empty, and note each one."""
        while (number := work.take()) is not None:
            work.note(number, ahead.End(ExitCode.OK, str(os.getpid()), None, is_compiled=False))
        return ExitCode.OK

    with tempfile.TemporaryFile() as numbers, tempfile.TemporaryFile() as ended:
        work = ahead.Work(fixtures, numbers, ended)
        expect("a list with a number is not empty", not work.is_empty())
        ends = proc.forked([functools.partial(drain, work)] * TAKERS, ahead.Places())
        work.ended.seek(0)
        lines = len(work.ended.readlines())
        noted = work.ends()
        expect(
            f"{TAKERS} processes take each of {LISTED} numbers one time: {lines} lines, {len(noted)} numbers",
            lines == LISTED and sorted(noted) == list(range(LISTED)) and all(end.status == ExitCode.OK for end in ends),
        )
        expect("then the list is empty, and it gives no number", work.is_empty() and work.take() is None)


def process_cases(expect: testing.Expect) -> None:
    """Hold the processes: one for many stored results, a new one after each compile, and the end of a server."""

    def compiled(build: Path, _source: Path, name: str) -> tuple[store.CompileResult, bool, None]:
        """Write the pid of the driver, and give a stored result, a compile, or the end of the process."""
        (build / f"{name}.pid").write_text(f"{os.getpid()} {os.environ.get('PLANTED_MARK')}", encoding="utf-8")
        if name.startswith("lost"):
            os.kill(os.getpid(), signal.SIGKILL)
        os.environ["PLANTED_MARK"] = "changed"
        return store.CompileResult(1, "", 2.0, 0.5, None), name.startswith("hit"), None

    names = ("hit1", "hit2", "run1", "hit3", "run2", "lost", "hit4", "hit5")
    with (
        tempfile.TemporaryDirectory(prefix="ahead-") as work_text,
        testing.environment_variable("PLANTED_MARK", "outside"),
        mock.patch.object(store, "compiled_fixture", compiled),
    ):
        build = Path(work_text)
        (build / ahead.COSTS_FILE).parent.mkdir()
        tests = [planted_fixture(build, name) for name in names]
        failed, printed = testing.captured(lambda: ahead.compile_each(build, tests, workers=1))
        words = {name: (build / f"{name}.pid").read_text(encoding="utf-8").split() for name in names}
        mark = os.environ.get("PLANTED_MARK")
        no_fixture, _ = testing.captured(lambda: ahead.compile_each(build, [], workers=1))
    groups = [{words[name][0] for name in group} for group in (names[:3], names[3:5], names[5:6], names[6:])]
    expect(
        f"a process takes stored results until its first compile, and a new one takes the next fixture: {words}",
        all(len(group) == 1 for group in groups) and len(set.union(*groups)) == len(groups),
    )
    expect("each fixture sees only its own environment", all(mark == "a=b" for _, mark in words.values()))
    expect("the environment of the command stays", mark == "outside")
    expect(
        "a fixture whose process ended is a problem, and the others go on",
        failed == 1 and "lost ends with 4: its process ended with no result" in printed,
    )
    expect("a build with no fixture has no problem", no_fixture == 0)


def worker_cases(expect: testing.Expect) -> None:
    """Hold the end of a worker whose server raises: it starts no other server, and the output names it."""

    def fails(_self: ahead.Work) -> int | None:
        """Raise before a fixture is taken."""
        raise OSError("a planted read error")

    with (
        tempfile.TemporaryDirectory(prefix="ahead-") as work_text,
        mock.patch.object(ahead.Work, "take", fails),
    ):
        build = Path(work_text)
        (build / ahead.COSTS_FILE).parent.mkdir()
        tests = [planted_fixture(build, name) for name in ("one", "two")]
        failed, printed = testing.captured(lambda: ahead.compile_each(build, tests, workers=1))
    expect(
        "a server that raises ends its worker, and each fixture is a problem",
        failed == len(tests) and "a worker ends with" in printed and "a planted read error" in printed,
    )


def refusal_cases(expect: testing.Expect) -> None:
    """Hold the second compile: one more run after a refusal of the store, and none after a kept or a stored result."""

    def compiled(build: Path, _source: Path, name: str) -> tuple[store.CompileResult, bool, None]:
        """Count the call, and give a result that the store refuses never, one time or each time."""
        path = build / f"{name}.calls"
        with open(path, "a", encoding="utf-8") as calls:
            calls.write("call\n")
        result = store.CompileResult(1, "", 2.0, 0.5, None)
        if name == "always" or (name == "once" and path.read_text(encoding="utf-8") == "call\n"):
            result.refusal = "a search directory changed"
        return result, name == "hit", None

    names = ("kept", "once", "always", "hit")
    with (
        tempfile.TemporaryDirectory(prefix="ahead-") as work_text,
        testing.environment_variable("PLANTED_MARK", ""),
        mock.patch.object(store, "compiled_fixture", compiled),
    ):
        build = Path(work_text)
        ends = [ahead.compile_one(planted_fixture(build, name), [work_text, f"/s/{name}.cpp", name]) for name in names]
        counts = {name: len((build / f"{name}.calls").read_text(encoding="utf-8").splitlines()) for name in names}
        for name in names:
            (build / f"{name}.calls").unlink()
        (build / ahead.COSTS_FILE).parent.mkdir()
        tests = [planted_fixture(build, name) for name in names]
        _, printed = testing.captured(lambda: ahead.compile_each(build, tests, workers=1))
    twice = [line for line in printed.splitlines() if "compiled two times: a search directory changed" in line]
    expect(
        f"the output names each fixture that compiled two times, with the reason: {twice}",
        len(twice) == 2 and any(" once compiled" in line for line in twice) and " always compiled" in "".join(twice),
    )
    expect(
        f"a compile whose result the store refuses runs one more time, and no other one does: {counts}",
        counts == {"kept": 1, "once": 2, "always": 2, "hit": 1},
    )
    expect(
        f"only a second refusal is a problem of the fixture: {ends}",
        [end.status for end in ends] == [ExitCode.OK, ExitCode.OK, ExitCode.FINDINGS, ExitCode.OK]
        and ends[2].text == "a search directory changed",
    )
    expect("only a stored result is no compile", [end.is_compiled for end in ends] == [True, True, True, False])


def part_cases(expect: testing.Expect) -> None:
    """Hold the parts of `loop test`: only the part with a fixture waits for the compile ahead."""
    build = Path("/b")
    fixture = planted_fixture(build, "neg_one")
    census = ctest_reader.TestEntry("census", ("/b/census",), {"DEPENDS": ("neg_one",)})
    tests = (fixture, ctest_reader.TestEntry("long", ("/b/long",)), census)
    held: list[tuple[list[list[str]], Sequence[frozenset[int]], frozenset[int]]] = []

    def run(
        commands: list[list[str]], _jobs: int, after: Sequence[frozenset[int]], beside: frozenset[int], *_: object
    ) -> list[int]:
        """Hold the runs, and give the exit 0 for each one."""
        held.append((commands, after, beside))
        return [0] * len(commands)

    with (
        tempfile.TemporaryDirectory(prefix="ahead-") as work_text,
        mock.patch.object(affected, "run_shards", run),
        mock.patch.object(affected, "build_program", lambda _build, _name: "ctest"),
        mock.patch.object(affected, "shard_directory", lambda _build, _state, number: Path(f"/shard/{number}")),
    ):
        run_tests = functools.partial(affected.run_tests, build, [["neg_one", "long"], ["census"]], Path(work_text), 2)
        testing.captured(lambda: run_tests([], tests))
        testing.captured(lambda: run_tests([], tests, ahead=["wait"]))
    (without, _, _), (commands, after, beside) = held
    expect("with no compile ahead, each run is a run of ctest", all(command[0] == "ctest" for command in without))
    names = [Path(command[command.index("--tests-from-file") + 1]).name for command in commands[:-1]]
    waits = {name: len(commands) - 1 in runs for name, runs in zip(names, after, strict=False)}
    expect("the wait is a run of its own that waits for nothing", commands[-1] == ["wait"] and after[-1] == frozenset())
    only_first = {"run-0.txt": True, "run-0-beside.txt": False, "run-1.txt": False}
    expect(f"only the run of the fixture waits for it: {waits}", waits == only_first)
    expect("a later layer needs the wait, so it is no run beside the others", len(commands) - 1 not in beside)


def block_cases(expect: testing.Expect) -> None:
    """Hold the command beside a block of the gate: when it runs, and that the end of the block stops it."""
    stopped: list[str] = []
    started = threading.Event()

    def run_logged(_words: list[str], log: str, _share: object, _limit: float, is_unwanted: Callable[[], bool]) -> int:
        """Run until the command is not wanted, as the command of the gate does."""
        started.set()
        stopped.append(log if testing.wait_until(is_unwanted, limit_s=300.0) else "no stop")
        raise gate.Stopped

    planted = mock.Mock()
    planted.gate.tree = Path("/tree")
    planted.gate.master = lambda name: [name]
    planted.run_logged = run_logged
    share = mock.Mock()
    planted.is_placed = False
    with gate.Step.compiling_ahead(planted, gate.BY_NAME[gate.ALWAYS], share):
        pass
    planted.is_placed = True
    with gate.Step.compiling_ahead(planted, gate.BY_NAME["tsan"], share):
        pass
    expect("one host, and each other configuration, compile no fixture ahead", not started.is_set())
    with gate.Step.compiling_ahead(planted, gate.BY_NAME[gate.ALWAYS], share):
        is_started = started.wait(300.0)
        expect("with a farm, the command goes on beside the block of default", is_started and not stopped)
    expect("the end of the block stops it", stopped == [f"{gate.ALWAYS}.ahead.log"])
    try:
        with gate.Step.compiling_ahead(planted, gate.BY_NAME[gate.ALWAYS], share):
            raise ValueError("a planted problem")
    except ValueError:
        expect("an error of the block stops it too, and goes to the caller", len(stopped) == 2)


def log_cases(expect: testing.Expect) -> None:
    """Hold the log of the build that a farm places before the tests: each round of a configuration has its own."""
    logs: list[str] = []

    def run_logged(_words: list[str], log: str, _share: object, _limit: float) -> int:
        """Give an error, so the steps after the build do not run."""
        logs.append(log)
        return 1

    planted = mock.Mock(is_placed=True, run_logged=run_logged)
    planted.gate.tree, planted.gate.logs = Path("/tree"), Path("/logs")
    planted.build_all = functools.partial(gate.Step.build_all, planted)
    configuration = gate.BY_NAME["tsan"]
    with mock.patch.object(gate, "configured_program", lambda _build, name: name):
        for is_again in (False, True):
            gate.Step.run_configured(planted, configuration, [], mock.Mock(), is_again)
    names = ("stamps.log", "test.log")
    wanted = [gate.log_name(configuration, name, is_again) for is_again in (False, True) for name in names]
    expect(f"the second round of a configuration keeps the logs of the first one: {logs}", logs == wanted)


def main(argv: list[str]) -> int:
    """Run each case, and return 0 when each case holds."""
    compiles = (compile_cases, list_cases, process_cases, worker_cases, refusal_cases)
    cases = (order_cases, lock_cases, *compiles, part_cases, block_cases, log_cases)
    return testing.run(__name__.removeprefix("assay."), argv, cases)

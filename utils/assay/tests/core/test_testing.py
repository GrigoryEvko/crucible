"""The test of assay.core.testing: the lines, the status and the usage of a run, and the planted program.

`guard selftest tests.core.test_testing` runs the test.  Each case writes one
line.  Exit 0 when each case holds, else 1.
"""

import contextlib
import functools
import io
import os
import sys
import tempfile
import time
from collections.abc import Sequence
from pathlib import Path

from assay.core import git, jobserver, proc, testing
from assay.core import meter as cost_meter
from assay.core import report as check_report
from assay.core.exit import ExitCode


def captured(argv: Sequence[str], groups: Sequence[testing.Group]) -> tuple[ExitCode, str, str]:
    """Run planted groups, and return the status, the standard output and the standard error."""
    out = io.StringIO()
    err = io.StringIO()
    with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
        status = testing.run("tests.planted", argv, groups)
    return status, out.getvalue(), err.getvalue()


def holds(expect: testing.Expect) -> None:
    """A planted group with one case that holds."""
    expect("a planted case that holds", True)


def fails(expect: testing.Expect) -> None:
    """A planted group with one case that does not hold."""
    expect("a planted case that does not hold", False)


def named_group(name: str, expect: testing.Expect) -> None:
    """A planted group whose one case holds and has the name of the group."""
    expect(name, True)


def run_cases(expect: testing.Expect) -> None:
    """Check the lines and the status of a run."""
    status, out, err = captured([], [holds, holds])
    expect(
        "a run with each case that holds returns OK, and writes one line for each case and one summary",
        status == ExitCode.OK
        and out
        == ("  ok   a planted case that holds\n  ok   a planted case that holds\ntests.planted: each case holds.\n")
        and not err,
    )
    status, out, err = captured([], [holds, fails, holds])
    expect(
        "a case that does not hold gives FINDINGS, and the run continues to the subsequent groups",
        status == ExitCode.FINDINGS
        and out.count("  ok   ") == 2
        and "  FAIL a planted case that does not hold\n" in out
        and out.endswith("tests.planted: FAILED, 1 case(s) did not hold\n"),
    )
    status, out, err = captured(["--extra"], [holds])
    expect(
        "an argument gives USAGE, writes the usage to the standard error and runs no group",
        status == ExitCode.USAGE
        and not out
        and err == "usage: guard selftest tests.planted [--part K/N], with 0 <= K < N <= 1\n",
    )
    planted = [functools.partial(named_group, name) for name in "abcde"]
    outs = [captured(["--part", f"{part}/2"], planted)[1].split() for part in range(2)]
    names = [[word for word in out if word in "abcde"] for out in outs]
    expect(f"each group is in one part: {names}", names == [["a", "c", "e"], ["b", "d"]])
    refused = (["--part"], ["--part", "2/2"], ["--part", "0/6"], ["--part", "0/0"], ["--part", "x/2"], ["--part", "1"])
    statuses = [captured(words, planted)[0] for words in refused]
    expect("a part that is not valid gives USAGE, and so does one with no group", set(statuses) == {ExitCode.USAGE})
    status, out, err = captured([], [])
    expect("a run with no group returns OK", status == ExitCode.OK and out == "tests.planted: each case holds.\n")


def writes_two_streams() -> tuple[str, int]:
    """A planted action: it writes to the two standard streams and returns a value that is not a status."""
    check_report.write_line("first")
    check_report.write_line("second", is_error=True)
    check_report.write_line("third")
    return "result", 3


def output_cases(expect: testing.Expect) -> None:
    """Check the output of one action of a case (the output of a case)."""
    result, text = testing.captured(writes_two_streams)
    expect(
        "captured gives the result of the action and the two streams in the sequence of the writes",
        result == ("result", 3) and text == "first\nsecond\nthird\n",
    )
    nothing, empty = testing.captured(lambda: None)
    expect("captured of an action that writes nothing gives an empty text", nothing is None and not empty)


def compiler_cases(expect: testing.Expect) -> None:
    """Check the patched compiler of each environment."""
    expect("ASSAY_TEST_CXX names the compiler", testing.patched_compiler({"ASSAY_TEST_CXX": "/opt/cxx"}) == "/opt/cxx")
    expect(
        "ASSAY_TEST_CXX comes before the prefix",
        testing.patched_compiler({"ASSAY_TEST_CXX": "/opt/cxx", "CRUCIBLE_GCC16_PREFIX": "/gcc"}) == "/opt/cxx",
    )
    expect(
        "the prefix gives g++-16p in usr/bin",
        testing.patched_compiler({"CRUCIBLE_GCC16_PREFIX": "/gcc"}) == "/gcc/usr/bin/g++-16p",
    )
    expect("no variable gives an empty text", testing.patched_compiler({}) == "")
    expect(
        "held_compiler() of a compiler file gives the file and a case that holds",
        held_of(__file__) == (__file__, [True]),
    )
    expect(
        "held_compiler() of a missing file gives None and a case that does not hold",
        held_of("/no/cxx") == (None, [False]),
    )


def held_of(named: str) -> tuple[str | None, list[bool]]:
    """Return the result of held_compiler() when ASSAY_TEST_CXX names a file, and the result of each case that it held."""
    held: list[bool] = []
    with testing.environment_variable("ASSAY_TEST_CXX", named):
        compiler = testing.held_compiler(lambda _name, is_held: held.append(is_held))
    return compiler, held


def environment_cases(expect: testing.Expect) -> None:
    """Check that environment_variable() sets or removes a variable for its block only (the environment of a case)."""
    name = "ASSAY_TEST_PLANTED_VARIABLE"
    with testing.environment_variable(name, "outer"):
        with testing.environment_variable(name, "inner"):
            inner = os.environ.get(name)
        after_inner = os.environ.get(name)
        with testing.environment_variable(name, None):
            removed = name not in os.environ
        after_removal = os.environ.get(name)
        try:
            with testing.environment_variable(name, "raised"):
                raise KeyError(name)
        except KeyError:
            pass
        after_exception = os.environ.get(name)
    expect(
        "environment_variable() sets a value and removes a variable for its block, and puts back the earlier value "
        "after the block and after an exception",
        (inner, after_inner, removed, after_removal, after_exception) == ("inner", "outer", True, "outer", "outer"),
    )
    expect("a variable that was not set is not set after the block", name not in os.environ)


def program_cases(expect: testing.Expect) -> None:
    """Check that planted_program() writes a script that runs with the Python of this process (the planted program)."""
    with tempfile.TemporaryDirectory(prefix="assay-testing-") as scratch:
        program = testing.planted_program(Path(scratch), "tool", "import sys\nprint(' '.join(sys.argv[1:]))\n")
        is_executable = os.access(program, os.X_OK)
        done = proc.run(proc.Command([program, "two", "words"], timeout_s=proc.QUICK_S))
    expect(
        "planted_program() writes an executable file in the directory, and the file runs its text",
        program.endswith("/tool") and is_executable and done.exit == 0 and done.out == "two words\n",
    )
    with tempfile.TemporaryDirectory(prefix="assay-testing-") as scratch:
        build = Path(scratch) / "a build"
        build.mkdir()
        ninja = testing.planted_ninja(Path(scratch))

        def printed(*words: str) -> tuple[int, str]:
            """Return the exit and the output of the planted ninja for some words after the build directory."""
            ran = proc.run(proc.Command([ninja, "-C", str(build), *words], timeout_s=proc.QUICK_S))
            return ran.exit, ran.out

        missing = printed("-t", "inputs", "all")
        for name in ("deps", "inputs", "inputs-one"):
            (build / f"{name}.txt").write_text(f"the text of {name}\n", encoding="utf-8")
        found = [printed("-t", "deps"), printed("-t", "inputs", "one"), printed("-t", "inputs", "two")]
    expect("the planted ninja fails for a build with no planted file", missing[0] != 0 and missing[1] == "")
    expect(
        f"the planted ninja prints the log, the inputs of a target and the inputs of each other target: {found}",
        found == [(0, f"the text of {name}\n") for name in ("deps", "inputs-one", "inputs")],
    )


def wait_cases(expect: testing.Expect) -> None:
    """Check wait_until() and wait_for_step() (the wait) and is_gone() (the end of a process) with short limits."""
    calls: list[int] = []

    def holds_on_third_call() -> bool:
        """Count each call, and hold from the third call."""
        calls.append(len(calls))
        return len(calls) >= 3

    expect(
        "wait_until() gives True when the condition holds before the limit",
        testing.wait_until(holds_on_third_call, 5.0, 0.001) and len(calls) >= 3,
    )
    answers = iter([False, True, False])
    is_held = testing.wait_until(lambda: next(answers), 5.0, 0.001)
    expect("wait_until() keeps the first answer that holds", is_held)
    started = time.monotonic()
    is_held = testing.wait_until(lambda: False, 0.05, 0.01)
    expect("wait_until() gives False after the limit when the condition never holds", not is_held)
    expect("wait_until() stops at the limit", time.monotonic() - started < 2.0)
    steps = iter([False, False, True, True])
    expect("wait_for_step() gives True when the step happens", testing.wait_for_step(lambda: next(steps), lambda: True))
    states = iter([True, True, False])
    is_held = testing.wait_for_step(lambda: False, lambda: next(states))
    expect("wait_for_step() gives False when the process ends with no step, with no wait for a limit", not is_held)
    late = iter([False, True])
    is_held = testing.wait_for_step(lambda: next(late), lambda: False)
    expect("wait_for_step() sees a step that came just before the end of the process", is_held)
    running = proc.start(proc.Command([sys.executable, "-c", "pass"], timeout_s=proc.QUICK_S))
    ended = running.wait()
    expect("is_gone() gives True for a process that ended", ended.exit == 0 and testing.is_gone(running.pid, 5.0))
    expect("is_gone() gives False for a process that runs", not testing.is_gone(os.getpid(), 0.05))
    expect("process_state() gives X for a process with no file of /proc", testing.process_state(-1) == "X")


def raises(expect: testing.Expect) -> None:
    """A planted group with one case that holds, and then an exception."""
    expect("a planted case before the exception", True)
    raise RuntimeError("planted group exception")


def writes_through_child(expect: testing.Expect) -> None:
    """A planted group with a child process that writes a line before the case of the group."""
    proc.run(
        proc.Command([sys.executable, "-c", "print('planted child line')"], timeout_s=60.0, stdout=proc.Output.INHERIT)
    )
    expect("a planted case after a child", True)


def forked_cases(expect: testing.Expect) -> None:
    """Check the groups at the same time: the same output as a run in sequence, an exception, and a broken jobserver."""
    sequence = (
        "  ok   a planted case that holds\n  FAIL a planted case that does not hold\n  ok   a planted case that holds\n"
        "tests.planted: FAILED, 1 case(s) did not hold\n"
    )
    with jobserver.serving(3) as server, testing.environment_variable(cost_meter.TEST_JOBSERVER_ENV, server.makeflags):
        status, out, err = captured([], [holds, fails, holds])
        expect(
            "with a jobserver, the groups run in child processes, and the output is the output of a run in sequence",
            status == ExitCode.FINDINGS and out == sequence and not err,
        )
        status, out, err = captured([], [raises, holds])
        expect(
            "a group that raises writes its traceback and counts one case that does not hold, and the next group runs",
            status == ExitCode.FINDINGS
            and "Traceback" in out
            and "planted group exception" in out
            and "  FAIL the group raises ended with the status 4\n" in out
            and out.endswith("  ok   a planted case that holds\ntests.planted: FAILED, 1 case(s) did not hold\n"),
        )
        status, out, err = captured([], [writes_through_child, holds])
        expect(
            "the output of a child process of a group comes before the next line of the group",
            status == ExitCode.OK and out.startswith("planted child line\n  ok   a planted case after a child\n"),
        )
    with testing.environment_variable(
        cost_meter.TEST_JOBSERVER_ENV, "-j3 --jobserver-auth=fifo:/nonexistent/jobs.fifo"
    ):
        status, out, err = captured([], [holds, fails, holds])
    expect(
        "a jobserver that cannot be opened gives the run in sequence, with the same output",
        status == ExitCode.FINDINGS and out == sequence and not err,
    )


def lock_test_cases(expect: testing.Expect) -> None:
    """Check that a lock test runs no case when its temporary directory is inside a git work tree."""
    with tempfile.TemporaryDirectory(prefix="testing-lock-") as work_text:
        work = Path(work_text)
        repository = work / "repository"
        repository.mkdir()
        git.init(repository)
        inside = repository / "tmp"
        inside.mkdir()
        outside = work / "outside"
        outside.mkdir()
        expect(
            "a directory of a work tree is inside a repository, and a planted directory with no repository is not",
            not testing.is_outside_repository(inside) and testing.is_outside_repository(outside),
        )
        ran: list[bool] = []

        def marks(_: testing.Expect) -> None:
            """A planted group that marks its run."""
            ran.append(True)

        out = io.StringIO()
        err = io.StringIO()
        with (
            testing.environment_variable("TMPDIR", str(inside)),
            contextlib.redirect_stdout(out),
            contextlib.redirect_stderr(err),
        ):
            tempfile.tempdir = None
            try:
                status = testing.run("tests.planted", [], [marks], is_lock_test=True)
            finally:
                tempfile.tempdir = None
        expect(
            "a lock test with a temporary directory inside a work tree runs no group, names the cause and gives "
            "FINDINGS",
            status == ExitCode.FINDINGS and not ran and "inside a git work tree" in err.getvalue(),
        )
        with (
            testing.environment_variable("TMPDIR", str(outside)),
            contextlib.redirect_stdout(io.StringIO()),
            contextlib.redirect_stderr(io.StringIO()),
        ):
            tempfile.tempdir = None
            try:
                status = testing.run("tests.planted", [], [marks], is_lock_test=True)
            finally:
                tempfile.tempdir = None
        expect(
            "a lock test with a temporary directory outside each repository runs its groups",
            status == ExitCode.OK and ran == [True],
        )


def main(argv: list[str]) -> int:
    """Run each case, and write one line for each."""
    return testing.run(
        __name__.removeprefix("assay."),
        argv,
        (
            run_cases,
            output_cases,
            compiler_cases,
            environment_cases,
            program_cases,
            wait_cases,
            forked_cases,
            lock_test_cases,
        ),
    )

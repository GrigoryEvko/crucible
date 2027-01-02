"""The limits of the measurement of the memory of each allocator: what a kept row promises, and what a compare prints.

`guard selftest tests.loop.test_beside_limits` runs the test.  Each case writes one line.  Exit 0 when each case holds,
else 1.

The planted program and the planted tree are those of tests.loop.test_beside.  No case reads the database of the host.
"""

import os
import tempfile
import threading
import time
from collections.abc import Sequence
from dataclasses import replace
from pathlib import Path
from unittest import mock

from assay.core import git, testing
from assay.loop import bench, bench_rows, beside, heavy, history
from assay.tests.loop import test_bench_rows, test_beside


def heavy_step_cases(expect: testing.Expect, root: Path, work: Path) -> None:
    """Hold that a run inside of `loop heavy`, beside a session of the gate, keeps no row."""
    git.commit_all(root, "The first commit")
    request = replace(test_beside.planted(root), wait_s=0.2)
    with heavy.gate_session(root), mock.patch.dict(os.environ, {heavy.STEP_VARIABLE: heavy.STEP_VALUE}):
        status, _ = test_beside.measured(request, work)
    conditions = [item.run.condition for item in test_beside.kept(root, work)]
    expect(
        f"a step of `loop heavy` beside a session of the gate keeps no row: {status} {conditions}",
        not conditions,
    )


def load_cases(expect: testing.Expect, root: Path, work: Path) -> None:
    """Hold that the condition of the kept rows gives the share of other processes, from planted samples of the host."""
    for share, text in ((None, "host of unknown load, 4 "), (10.0, "quiet host, "), (10.1, "busy host, ")):
        condition = beside.condition_of(4, share)
        expect(f"a share of {share} percent gives: {condition}", condition.startswith(text))
    git.commit_all(root, "The first commit")
    # The host has one CPU.  It is busy for 1e6 s beside 0 s of the cells, so each time of the runs gives a busy host.
    samples = [history.HostSample(busy_s, 1, 0.0, 0.0) for busy_s in (0.0, 1e6)]
    with mock.patch.object(history, "sample_host", mock.Mock(side_effect=samples)):
        status, lines = test_beside.measured(test_beside.planted(root), work)
    conditions = [item.run.condition for item in test_beside.kept(root, work)]
    expect(
        f"the rows of a busy host say it, and so do the lines: {status} {conditions}",
        len(conditions) == 1 and conditions[0].startswith("busy host, ") and conditions[0] in lines,
    )


def program_cases(expect: testing.Expect, root: Path, work: Path) -> None:
    """Hold that a program that a different build replaces during the runs gives no kept row."""
    git.commit_all(root, "The first commit")
    request = test_beside.planted(root)
    program = root / bench.DEFAULT_BUILD / beside.SUITE.program
    other = program.with_name("other")
    other.write_bytes(test_beside.PROGRAM.replace(b'"peak": 1100', b'"peak": 1900'))
    other.chmod(0o755)
    run_cells = beside.run_cells

    def replaced(*words: object) -> object:
        """Replace the program at the start of the runs, as a build in the same build directory does."""
        other.replace(program)
        return run_cells(*words)  # type: ignore[arg-type]

    with mock.patch.object(beside, "run_cells", replaced):
        status, _ = test_beside.measured(request, work)
    found = test_beside.kept(root, work)
    peaks = {row.median for item in found for (_, kind), row in item.rows.items() if kind == "peak"}
    expect(f"a replaced program keeps no row: {status}, the kept peaks are {peaks}", not found)


def commit_cases(expect: testing.Expect, root: Path, work: Path) -> None:
    """Hold that --commit refuses a commit whose build flags differ, because the flags decide the measured code."""
    (root / "CMakePresets.json").write_text('{"flags": "-O3"}\n', encoding="utf-8")
    first = git.commit_all(root, "The first commit")
    request = test_beside.planted(root)
    (root / "CMakePresets.json").write_text('{"flags": "-O0"}\n', encoding="utf-8")
    git.commit_all(root, "Change the flags")
    status, _ = test_beside.measured(replace(request, commit=first), work)
    names = [item.run.commit_id == first for item in test_beside.kept(root, work)]
    expect(f"--commit refuses a commit with other build flags: {status}, rows of that commit: {names}", not names)


def window_cases(expect: testing.Expect, root: Path, work: Path) -> None:
    """Hold that a landing that starts during the runs gets the host at once: the command ends its cells for it."""
    git.commit_all(root, "The first commit")
    request = test_beside.planted(root)
    (root / bench.DEFAULT_BUILD / beside.SUITE.program).with_name("slow").touch()
    waited: list[float] = []
    pids: list[int] = []
    has_ended = threading.Event()

    def land() -> None:
        """Take a lease of the gate when the cells run, as the first step of a landing does."""
        pids.extend(test_beside.cell_pids(root, request.jobs, lambda: not has_ended.is_set()))
        with heavy.private_pool() as directory:
            pool = heavy.Pool(directory, 4)
            begin = time.monotonic()
            with heavy.gate_session(root), heavy.leased(root, 1, pool, is_gate=True):
                waited.append(time.monotonic() - begin)

    landing = threading.Thread(target=land)
    landing.start()
    status, _ = test_beside.measured(request, work)
    has_ended.set()
    landing.join()
    alive = [pid for pid in pids if test_beside.is_alive(pid)]
    expect(
        f"a landing waits for no cell: it waited {waited[0]:.1f} s beside cells of {test_beside.SLOW_S} s, {alive} of "
        f"{len(pids)} cells are left, and the command says: {status}",
        waited[0] < test_beside.SLOW_S / 2
        and len(pids) == request.jobs
        and not alive
        and "a landing started" in str(status)
        and not test_beside.kept(root, work),
    )


def zero_cases(expect: testing.Expect) -> None:
    """Hold that the line of a rise from zero gives no change of zero percent."""
    mib = bench_rows.MIB
    first = test_bench_rows.measurement("a" * 40, "t1", test_bench_rows.row(0, kind="offered-30s"))
    second = test_bench_rows.measurement("b" * 40, "t2", test_bench_rows.row(400 * mib, kind="offered-30s"))
    line = bench_rows.compare_lines(first, second, is_every=False)[2]
    expect(f"a rise from 0 to 400 MiB is no change of 0 %: {line.strip()}", "+0.0%" not in line)


def main(argv: Sequence[str]) -> int:
    """Run each group of cases in a repository and a work directory of its own, and return 0 when each case holds."""

    def in_scratch(expect: testing.Expect) -> None:
        """Run the groups that need a tree, as a command with no heavy step around it."""
        for group in (heavy_step_cases, load_cases, program_cases, commit_cases, window_cases):
            with (
                testing.environment_variable(heavy.STEP_VARIABLE, None),
                git.scratch_repository(test_beside.FILES) as root,
                tempfile.TemporaryDirectory(prefix="work-") as work,
            ):
                group(expect, root, Path(work))

    return testing.run(__name__.removeprefix("assay."), list(argv), (zero_cases, in_scratch), is_lock_test=True)

"""The test of the measurement of the memory of each allocator (assay.loop.beside), with a planted program.

`guard selftest tests.loop.test_beside` runs the test.  Each case writes one line.  Exit 0 when each case holds, else 1.

The planted program is a script with the cells of each allocator, whose values come from a file beside it.  So no case
takes the memory of a real cell, and no case needs a build.  The repository and the work directory are throwaway ones.
"""

import contextlib
import io
import os
import tempfile
from collections.abc import Sequence
from dataclasses import replace
from pathlib import Path
from unittest import mock

from assay.core import git, testing
from assay.core.exit import ExitCode
from assay.loop import bench, bench_rows, beside, cells, database, heavy

# The planted program.  Its file `lost` names the allocators with no cell, and its file `failing` those whose run fails.
PROGRAM = b"""#!/bin/bash
here=$(dirname "$0")
allocators="ours-helper ours mimalloc jemalloc jemalloc-bg snmalloc glibc"
if [ "$1" = --list ]; then
  for name in $allocators; do
    if [ -f "$here/lost-$name" ]; then continue; fi
    echo '{"cell": "churn/small/512MiB/8t/'$name'", "seconds": 1, "bytes": 1024, "threads": 8}'
  done
  exit 0
fi
if [ -f "$here/failing" ]; then echo "a planted failure" >&2; exit 1; fi
echo '{"cell": "'$2'", "family": "churn/small", "host": "plain",' \\
  '"memory": {"live": 1000, "peak": 1100, "peak_huge": 550, "peak_offered": 0, "held_30s": 50,' \\
  '"offered_30s": 20},' \\
  '"frames": {"asked": 200, "huge": 150}}'
"""
PINS = b"""# Planted pins.
format 1
pin jemalloc via=host version=5.1 | planted
pin mimalloc via=host version=3.1 | planted
pin snmalloc via=host version=0.1 | planted
"""
# The planted `loop heavy` of the tree, which builds nothing.  With the file `moving` in the folder of the program, the
# tree changes during the build, and with the file `broken` the build fails.
LOOP = b"""import pathlib
import sys

root = pathlib.Path(__file__).resolve().parents[2]
folder = root / "build-bench" / "bench"
if (folder / "moving").exists():
    (root / "src" / "a.cpp").write_text("int moved;\\n", encoding="utf-8")
sys.exit(7 if (folder / "broken").exists() else 0)
"""
FILES = {
    "utils/bin/loop": LOOP,
    "include/a.h": b"int a;\n",
    "src/a.cpp": b"int b;\n",
    "bench/a.cpp": b"int c;\n",
    "utils/pins.txt": PINS,
    ".gitignore": b"build-bench/\n",
}


def planted(root: Path) -> beside.Request:
    """Write the planted program into the build of a tree, and return a request to measure it."""
    program = root / bench.DEFAULT_BUILD / beside.SUITE.program
    program.parent.mkdir(parents=True)
    program.write_bytes(PROGRAM)
    program.chmod(0o755)
    return beside.Request(root, "", 2, 4, 5.0, (), should_build=True, should_keep=True)


def measured(request: beside.Request, work: Path) -> tuple[int | str, str]:
    """Return the exit of a measurement or the text of its refusal, and its lines."""
    lines = io.StringIO()
    with contextlib.redirect_stdout(lines), contextlib.redirect_stderr(lines):
        try:
            status: int | str = beside.measure(request, work)
        except (beside.BesideError, heavy.WindowRefused) as problem:
            status = str(problem)
    return status, lines.getvalue()


def kept(root: Path, work: Path) -> list[bench_rows.Measurement]:
    """Return the kept measurements of a work directory."""
    return bench_rows.measurements_of(root, "HEAD", beside.NAME, work)


def value_cases(expect: testing.Expect) -> None:
    """Hold the kinds and the units of the values of one run, and the rows of some runs."""
    values = {
        "memory.live": 1000.0,
        "memory.peak": 1250.0,
        "memory.peak-huge": 625.0,
        "memory.peak-offered": 125.0,
        "memory.held-5s": 80.0,
        "frames.asked": 400.0,
        "frames.huge": 100.0,
        "host.compacted-pages": 3.0,
    }
    found = beside.kinds_of(values)
    expect(
        f"a run gives its bytes and its shares in percent: {found}",
        found
        == {
            "live": ("bytes", 1000.0),
            "peak": ("bytes", 1250.0),
            "extra": ("percent", 25.0),
            "peak-huge": ("percent", 50.0),
            "peak-offered": ("percent", 10.0),
            "fresh-huge": ("percent", 25.0),
            "held-5s": ("bytes", 80.0),
        },
    )
    outcomes = [cells.Outcome("cell", {**values, "memory.held-5s": held}) for held in (90.0, 70.0, 80.0)]
    rows = {row.kind: row for row in beside.rows_of([*outcomes, cells.Outcome("cell", failure="planted")])}
    expect(
        f"the rows hold the median, the least and the most of the runs with values: {rows['held-5s']}",
        rows["held-5s"] == database.BenchRow("cell", "held-5s", "bytes", 80.0, 70.0, 90.0, 3),
    )
    for title, change in (("no live value", {"memory.live": 0.0}), ("no frames", {"frames.asked": 0.0})):
        try:
            beside.kinds_of(values | change)
            said = ""
        except beside.BesideError as problem:
            said = str(problem)
        expect(f"a run with {title} is refused: {said}", "no usable value" in said)


def measure_cases(expect: testing.Expect, root: Path, work: Path) -> None:
    """Hold a whole measurement, and each reason to keep no row."""
    first = git.commit_all(root, "The first commit")
    request = planted(root)
    status, lines = measured(request, work)
    found = kept(root, work)
    expect(f"a measurement ends with no error: {status}", status == ExitCode.OK)
    expect(
        f"it keeps one measurement of the commit of the tree: {len(found)}",
        len(found) == 1 and found[0].run.commit_id == first and len(found[0].rows) == 7 * 8,
    )
    run = found[0].run
    expect(f"the run names its references: {run.versions}", "jemalloc 5.1, mimalloc 3.1, snmalloc 0.1" in run.versions)
    texts = [run.condition, run.versions, *(name for key in found[0].rows for name in key)]
    strange = [text for text in texts if str(root) in text or root.name in text or str(Path.home()) in text]
    expect(f"no text of the rows names the tree or the home directory: {strange}", not strange)
    table = [line.split() for line in lines.splitlines() if line.startswith("ours ")]
    expect(f"the lines hold a table with a line for each allocator: {table}", bool(table) and "10.0" in table[0])

    status, _ = measured(replace(request, should_keep=False), work)
    expect("--print keeps no row", status == ExitCode.OK and len(kept(root, work)) == 1)
    status, _ = measured(replace(request, should_build=False), work)
    expect("--no-build keeps no row", status == ExitCode.OK and len(kept(root, work)) == 1)
    name = "churn/small/512MiB/8t/glibc"
    status, lines = measured(replace(request, names=(name,)), work)
    has_one = "\nglibc " in lines and "\nours " not in lines
    expect("--cell runs one cell and keeps no row", has_one and len(kept(root, work)) == 1)
    status, _ = measured(replace(request, names=("no/cell",)), work)
    expect(f"an unknown cell is refused: {status}", "no cell no/cell" in str(status))

    folder = (root / bench.DEFAULT_BUILD / beside.SUITE.program).parent
    (folder / "lost-snmalloc").touch()
    status, _ = measured(request, work)
    expect(f"a build with no snmalloc is refused: {status}", "no cell of snmalloc" in str(status))
    (folder / "lost-snmalloc").unlink()
    (folder / "failing").touch()
    status, lines = measured(request, work)
    expect("a failed run keeps no row, and the lines give the reason", status == 1 and "a planted failure" in lines)
    (folder / "failing").unlink()
    (folder / "broken").touch()
    status, _ = measured(request, work)
    expect(f"a broken build is refused: {status}", "ends with 7" in str(status))
    (folder / "broken").unlink()
    (folder / "moving").touch()
    status, _ = measured(request, work)
    expect(f"a tree that changes during the build is refused: {status}", "changed during the build" in str(status))
    expect("no refused measurement wrote a row", len(kept(root, work)) == 1)


def commit_cases(expect: testing.Expect, root: Path, work: Path) -> None:
    """Hold the commit that the rows name."""
    first = git.commit_all(root, "The first commit")
    request = planted(root)
    (root / "bench" / "a.cpp").write_text("int d;\n", encoding="utf-8")
    status, lines = measured(request, work)
    expect(
        "a tree with a change keeps no row",
        status == ExitCode.OK and "no row is kept" in lines and not kept(root, work),
    )
    second = git.commit_all(root, "Change the bench")
    status, _ = measured(replace(request, commit=first), work)
    names = [item.run.commit_id for item in kept(root, work)]
    expect("--commit names a commit with the same code", status == ExitCode.OK and names == [first] and first != second)
    (root / "src" / "a.cpp").write_text("int e;\n", encoding="utf-8")
    git.commit_all(root, "Change the code")
    status, _ = measured(replace(request, commit=first), work)
    expect(f"--commit refuses a commit with other code: {status}", "differ from those of HEAD" in str(status))
    status, _ = measured(replace(request, commit="no-commit"), work)
    expect(f"--commit refuses an unknown commit: {status}", "knows no commit" in str(status))


def window_cases(expect: testing.Expect, root: Path, work: Path) -> None:
    """Hold that a landing refuses the measurement, and that a step of an entry takes no second window."""
    git.commit_all(root, "The first commit")
    request = replace(planted(root), wait_s=0.2)
    with heavy.gate_session(root):
        status, _ = measured(request, work)
        expect(f"a session of the gate refuses the measurement: {status}", "a session of the gate ran" in str(status))
        with mock.patch.dict(os.environ, {heavy.STEP_VARIABLE: heavy.STEP_VALUE}):
            status, _ = measured(request, work)
        expect("a step that holds the host already begins", status == ExitCode.OK)


def main(argv: Sequence[str]) -> int:
    """Run each group of cases in a repository and a work directory of its own, and return 0 when each case holds."""

    def in_scratch(expect: testing.Expect) -> None:
        """Run the groups that need a tree."""
        for group in (measure_cases, commit_cases, window_cases):
            with git.scratch_repository(FILES) as root, tempfile.TemporaryDirectory(prefix="work-") as work:
                group(expect, root, Path(work))

    return testing.run(__name__.removeprefix("assay."), list(argv), (value_cases, in_scratch), is_lock_test=True)

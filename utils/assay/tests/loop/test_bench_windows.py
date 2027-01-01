"""The test of the scan of the timed windows before a run of `loop bench` (assay.loop.bench_windows).

`guard selftest tests.loop.test_bench_windows` runs the test.  Each case writes
one line.  Exit 0 when each case holds, else 1.

A planted script stands in place of the scan, and a planted reply of CMake
gives the build type.  The scan itself has its own control, the test
bench_window_probe: a loop in cold code that it must refuse.
"""

import os
import tempfile
from collections.abc import Iterator
from contextlib import contextmanager
from pathlib import Path
from unittest import mock

from assay.core import testing
from assay.loop import bench_windows
from assay.readers import cmake as cmake_reader


@contextmanager
def planted() -> Iterator[tuple[Path, Path]]:
    """Give a root and a program, with a cache of their own."""
    with tempfile.TemporaryDirectory(prefix="test-bench-windows-") as directory:
        root = Path(directory)
        program = root / "bench_a"
        program.write_bytes(b"the first code")
        with mock.patch.dict(os.environ, {"CRUCIBLE_CACHE_DIR": str(root / "cache")}):
            yield root, program


def plant(root: Path, build_type: str, exit_status: int) -> Path:
    """Write a build with one build type and a scan that ends with one exit, and return the build.

    The scan adds a line to the file runs for each of its runs.
    """
    script = root / bench_windows.SCRIPT
    script.parent.mkdir(parents=True, exist_ok=True)
    script.write_text(
        "import sys\n"
        "with open(sys.argv[2] + '/runs', 'a') as runs:\n"
        "    runs.write('run\\n')\n"
        "print('check_windows:', sys.argv[1], sys.argv[3].rsplit('/', 1)[-1])\n"
        "print('a window in cold code')\n"
        "print('the error of the scan', file=sys.stderr)\n"
        f"sys.exit({exit_status})\n",
        encoding="utf-8",
    )
    build = root / f"build-{build_type}"
    cmake_reader.plant(build, cache={bench_windows.BUILD_TYPE: build_type})
    return build


def count_runs(root: Path) -> int:
    """Return how many times the planted scan ran."""
    runs = root / "runs"
    return len(runs.read_text(encoding="utf-8").splitlines()) if runs.is_file() else 0


def verdict_cases(expect: testing.Expect) -> None:
    """Hold what each exit of the scan gives."""
    with planted() as (root, program):
        lines = bench_windows.refusal_of(root, plant(root, "Release", 1), program)
        expect(
            f"a refused window refuses the bench, with the lines of the scan: {lines}",
            lines == ("check_windows: scan bench_a", "a window in cold code"),
        )
        for status in (0, 77):
            found = bench_windows.refusal_of(root, plant(root, "Release", status), program)
            expect(f"the exit {status} of the scan refuses nothing", found == ())
        found = bench_windows.refusal_of(root, plant(root, "Debug", 1), program)
        expect("a Debug build has no scan, because its windows are no code of record", found == ())
        try:
            bench_windows.refusal_of(root, plant(root, "Release", 2), program)
            expect("a scan with no verdict gives an error", False)
        except bench_windows.ScanError as problem:
            expect(
                f"a scan with no verdict gives an error with its text: {problem}",
                "the exit 2" in str(problem) and "the error of the scan" in str(problem),
            )
        try:
            bench_windows.refusal_of(root, root / "no-build", program)
            expect("a build with no reply of CMake gives an error", False)
        except bench_windows.ScanError as problem:
            expect(f"a build with no reply of CMake gives an error: {problem}", "no build type" in str(problem))


def kept_cases(expect: testing.Expect) -> None:
    """Hold when a scan runs again."""
    with planted() as (root, program):
        build = plant(root, "Release", 1)
        first = bench_windows.refusal_of(root, build, program)
        again = bench_windows.refusal_of(root, build, program)
        expect(
            f"an unchanged program keeps its refusal with no scan: {count_runs(root)} run",
            first == again and len(first) == 2 and count_runs(root) == 1,
        )
        program.write_bytes(b"the second code")
        bench_windows.refusal_of(root, build, program)
        expect("a changed program gets a scan", count_runs(root) == 2)
        plant(root, "Release", 0)
        found = bench_windows.refusal_of(root, build, program)
        expect("a changed scan judges the same program again", found == () and count_runs(root) == 3)
        bench_windows.refusal_of(root, build, program)
        expect("a pass stands too", count_runs(root) == 3)
        plant(root, "Release", 2)
        for _ in range(2):
            try:
                bench_windows.refusal_of(root, build, program)
            except bench_windows.ScanError:
                continue
        expect("a scan with no verdict keeps nothing", count_runs(root) == 5)


def main(argv: list[str]) -> int:
    """Run each case, and write one line for each."""
    return testing.run(__name__.removeprefix("assay."), argv, (verdict_cases, kept_cases))

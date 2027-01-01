"""bench_windows — refuse a bench whose timed windows do not measure their rows (`loop bench`).

The scan
    test/bench_windows/check_windows.py reads the machine code of a bench and
    refuses a timed window that measures nothing or in cold code.  GCC takes each
    block that always runs after a call of a cold function for cold, and it
    optimizes such a block for size.  A row there gives the time of other code
    than the code of the hot path.  A wrong row looks like each other row, so no
    person sees it in the numbers.

    Each bench has a test bench_windows_NAME with this scan, but only the
    nightly run builds the benches with the flags of a release.  So `loop bench`
    scans the program of each bench before its claim, and a refused bench does
    not run.  No claim waits for a scan.  An A/B only prints the refusal, because
    it can compare a bench with its repair.

    Only a Release build of x86-64 has such windows, so the scan of each other
    build gives no refusal.

Kept scans
    A verdict stands in the cache STORE under the key of the bytes of the
    program, the script and the modules of SOURCES.  So an unchanged program
    needs no scan.  A scan that ends with no verdict keeps nothing.

`guard selftest tests.loop.test_bench_windows` does a test of the module.
"""

import hashlib
import json
import sys
from pathlib import Path

from assay.core import cache, proc
from assay.core.exit import ExitCode
from assay.loop import bench_record
from assay.readers import cmake as cmake_reader

SCRIPT = Path("test/bench_windows/check_windows.py")
# The modules that the script takes its walk and its reader of the code from.
SOURCES = (Path("utils/assay/guard/engines/elf/codegen_shapes.py"), Path("utils/assay/readers/objdump.py"))
BUILD_TYPE = "CMAKE_BUILD_TYPE"
STORE = "bench-windows"
# The limit of one scan.  A scan of the largest bench takes some seconds.
LIMIT_S = 300.0


class ScanError(Exception):
    """The scan gives no verdict, so the bench has none either."""


def refusal_of(root: Path, build_dir: Path, program: Path) -> tuple[str, ...]:
    """Return the lines of the scan that refuses a window of a bench, or nothing for a bench that it accepts.

    Complexity: one disassembly of the program, or one read of it for a kept scan.

    Args:
        root: The source tree with the script of the scan
        build_dir: The build of the program
        program: The program of the bench

    Raises:
        ScanError: If the cache of the build does not read, or if the scan ends with another exit than its verdicts
    """
    try:
        build_type = cmake_reader.cache_value(build_dir, BUILD_TYPE) or ""
    except cmake_reader.CmakeError as problem:
        raise ScanError(
            f"the cache of {build_dir} does not read, so the scan of {program.name} has no build type: {problem}"
        ) from None
    if build_type != "Release":
        return ()
    kept = kept_path(root, program)
    if kept is not None and kept.is_file():
        return tuple(json.loads(kept.read_text(encoding="utf-8")))
    lines = scanned(root, program)
    if kept is not None:
        cache.write_atomic(kept, json.dumps(lines).encode("utf-8"))
        cache.hold_bound(kept.parent.parent, cache.LIMITS[STORE])
    return lines


def kept_path(root: Path, program: Path) -> Path | None:
    """Return the file of the kept scan of a program, or None when the caches are off (the kept scans).

    The lines of a scan name the program, so the key holds the name too.  Complexity: one read of each file.
    """
    store = cache.cache_root(STORE)
    if store is None:
        return None
    key = [
        program.name,
        *(bench_record.program_hash(path) for path in (program, *(root / file for file in (SCRIPT, *SOURCES)))),
    ]
    return store / hashlib.sha256(json.dumps(key).encode("utf-8")).hexdigest() / "scan.json"


def scanned(root: Path, program: Path) -> tuple[str, ...]:
    """Scan a program, and return the lines of a refusal, or nothing for a program that the scan accepts.

    Raises:
        ScanError: If the scan ends with another exit than its verdicts
    """
    words = (sys.executable, str(root / SCRIPT), "scan", str(root), str(program))
    try:
        completed = proc.run(proc.Command(words, timeout_s=LIMIT_S))
    except proc.ToolFailed as problem:
        raise ScanError(f"the scan of the timed windows of {program.name} did not run: {problem}") from None
    if completed.exit in (ExitCode.OK, ExitCode.SKIPPED):
        return ()
    if completed.exit == ExitCode.FINDINGS:
        return tuple(completed.out.splitlines())
    raise ScanError(
        f"the scan of the timed windows of {program.name} ended with the exit {completed.exit}: "
        f"{completed.err.strip()[-400:]}"
    )

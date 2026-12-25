"""Compile each probe of a heavy compile-time gate, and fail when it costs more than its ceiling.

usage: check_ceilings.py BUILD_DIR SOURCE_ROOT [--measure], or check_ceilings.py --selftest

Probes
    Each file probe_*.cpp of this directory runs one heavy gate of the base on
    a fixed input, such as the checkpoint verdict of fixy/session/Checkpoint.h.
    Its line "// measured: N G instructions" gives the user instructions of
    the compiler for the probe when the probe was written.  The ceiling of the
    probe is CEILING_FACTOR times that count.  A gate that loses its cache, or
    a walk that grows with the paths of a protocol in place of its nodes, then
    costs many times its count, and the check fails.  The ceiling is in the
    probe, so the check has no ledger.

Compile
    The compile of a probe is the compile of REFERENCE_UNIT in the compile
    database of the build, with the probe as its source and -fsyntax-only.  The
    probe then gets the flags of a test of the session layer, with the
    quarantine plugin.  The compile writes no file: the check removes -c, -o
    and the words of a dependency file.  With -fsyntax-only and no report
    directory, the plugin writes its findings as notes and no file
    (utils/tools/quarantine/plugin.cpp).  The count then holds the gate, the
    headers and the census of the plugin, as the compile of a test does.

Count
    The count is the user instructions of the compiler and of each process
    that it starts, from a hardware counter (the instruction count of
    utils/assay/core/meter.py).  The count changes by less than 0.1 % between
    two compiles at each load of the host, and the wall time does not stay
    so.  A host with no exact counter, and a build with no REFERENCE_UNIT,
    give the exit SKIPPED.

Operations
    A probe with the line "// operations: N" also states that its heaviest
    constant evaluation counts the same operations under the flags of each
    build.  The verdict of a gate at the operation limit of a constant
    evaluation (-fconstexpr-ops-limit) then does not depend on the build.  A
    gate that runs a body of the standard library that a macro of the build
    changes breaks that: the sanitizer guards of each std::vector operation in
    the Debug build with AddressSanitizer cost the checkpoint walk of
    fixy/session/Checkpoint.h about 3 % more operations, so one pair met the
    limit in Debug and not in Release.  The check finds the count of the probe
    under the flags of this build, the smallest limit at which the probe
    compiles, and then compiles the probe under the plain flags at that count
    and one below it.  The plain flags are the flags of this build with no
    sanitizer, no macro of the library checks, no NDEBUG and no contract
    semantic (PLAIN_DROPPED).  Each build runs the check, so each build must
    count what the plain flags count.  N is the count when the probe was
    written.  A probe whose count moved still passes, after a search of its
    count, and the check prints the new count for its line.  This check needs
    no instruction counter.

    The output of a test that passes gets no reader, so a stale line can stay
    for a long time.  Thus the check keeps the count that it found in
    KEPT_DIRECTORY of the build, and the next run starts there.  A stale line
    then costs one search for each build.  The kept count is only the start of
    the search: each run compiles the probe at the count and one below it,
    under both flags.

--measure prints the count of each probe and judges no ceiling.  --selftest
checks the search with planted counts and compiles nothing.  Exit 0 when
each probe is at or below its ceiling and counts the same operations under
the plain flags, 1 when one is above it, counts a different number of
operations or does not compile, 2 on a usage error, 77 for a skip.
"""

from __future__ import annotations

import json
import re
import shlex
import subprocess
import sys
import tempfile
from collections.abc import Callable, Sequence
from concurrent.futures import Executor, ThreadPoolExecutor
from pathlib import Path

# The unit of the compile database whose flags each probe gets (the compile).
REFERENCE_UNIT = "test/fixy/test_session_checkpoint_work_bound.cpp"
# The ceiling of a probe as a multiple of its measured count (the probes).
CEILING_FACTOR = 2.0
# The line of a probe that gives its measured count, in G (10^9) instructions.
MEASURED_LINE = re.compile(r"^// measured: ([0-9]+(?:\.[0-9]+)?) G instructions$", re.MULTILINE)
GIGA = 1e9
# The time limit of one compile, in seconds.  A walk of the paths of a protocol can run for hours.
COMPILE_S = 900
# The exits of the check.
OK, FAILED, USAGE, SKIPPED = 0, 1, 2, 77
# The words that the compile of a probe drops, and the words whose next word it drops too (the compile).
DROPPED_WORDS = frozenset({"-c", "-MD", "-MMD"})
DROPPED_PAIRS = frozenset({"-o", "-MF", "-MT", "-MQ"})
# The line of a probe that gives the operations of its heaviest constant evaluation (the operations).
OPERATIONS_LINE = re.compile(r"^// operations: ([0-9]+)$", re.MULTILINE)
# The prefix of the operation limit of a compile, and a word of the refusal of a compile that meets it.
LIMIT_PREFIX = "-fconstexpr-ops-limit="
LIMIT_WORD = "constexpr-ops-limit"
# The prefixes of the words that the plain flags drop, and the word that they add (the operations).
PLAIN_DROPPED = ("-fsanitize=", "-fno-sanitize-recover", "-D_GLIBCXX_ASSERTIONS", "-D_GLIBCXX_SANITIZE_VECTOR",
                 "-DNDEBUG", "-UNDEBUG", "-fcontract-evaluation-semantic=", "-DCRUCIBLE_CONTRACT_SEMANTIC_IGNORE",
                 LIMIT_PREFIX)
PLAIN_ADDED = "-D_GLIBCXX_NO_ASSERTIONS"
# The most compiles at one time.  The test asks ctest for as many processors (test/CMakeLists.txt, compile_ceilings).
JOBS = 8
# The directory of a build with the count of each probe that a run found (the operations).
KEPT_DIRECTORY = "compile-cost"
# The searches of the operations (--selftest): the hint, the count, and the most steps of the search.
SEARCH_CASES: tuple[tuple[int, int, int], ...] = (
    (423773, 423773, 1),
    (423773, 423774, 5),
    (423773, 426311, 6),
    (423773, 423772, 7),
    (423773, 420001, 7),
    (423773, 1, 7),
    (423773, 40 * 423773, 11),
    (1, 1, 1),
    (1, 2, 2),
    (2, 1, 1),
    (1, 423773, 13),
)


def reference_command(build: Path) -> tuple[list[str], str, str] | None:
    """Return the words, the working directory and the source of the compile of REFERENCE_UNIT, or None."""
    database = build / "compile_commands.json"
    if not database.is_file():
        return None
    for entry in json.loads(database.read_text(encoding="utf-8")):
        if entry["file"].endswith(REFERENCE_UNIT):
            words = entry["arguments"] if "arguments" in entry else shlex.split(entry["command"])
            return list(words), entry["directory"], entry["file"]
    return None


def probe_command(words: list[str], source: str, probe: Path) -> list[str]:
    """Return the compile of a probe: the reference words with the probe as the source and -fsyntax-only."""
    kept: list[str] = []
    skip_next = False
    for word in words:
        if skip_next:
            skip_next = False
            continue
        if word in DROPPED_PAIRS:
            skip_next = True
            continue
        if word in DROPPED_WORDS:
            continue
        kept.append(str(probe) if word == source else word)
    return [*kept, "-fsyntax-only"]


def counted_compile(command: list[str], directory: str) -> tuple[int | None, str]:
    """Run one compile under the instruction counter, and give its count, or None, and its error output."""
    from assay.core import meter

    descriptor = meter.open_instruction_counter()
    if descriptor is None:
        return None, ""
    try:
        done = subprocess.run(command, cwd=directory, capture_output=True, text=True, timeout=COMPILE_S, check=False)
    except subprocess.TimeoutExpired:
        meter.read_instruction_counter(descriptor)
        return -1, f"the compile ran for more than {COMPILE_S} s"
    count = meter.read_instruction_counter(descriptor)
    if done.returncode != 0:
        return -1, done.stderr[-4000:]
    return count, ""


# The count of one compile of a command in a directory, as counted_compile() gives it (the stable count).
CountOf = Callable[[list[str], str], tuple[int | None, str]]


class CompileFailure(Exception):
    """A counted compile of a stable count that fails, with the error output of the compile (the stable count)."""


def stable_count(command: list[str], directory: str, count_of: CountOf = counted_compile) -> tuple[int | None, str]:
    """Count one compile through stable_count() of assay.core.meter, and give the count and an error (the stable count).

    The counter of a KVM guest can lose a part of a count with no sign (a
    lost count of assay.core.meter), and a check of a small difference of
    counts turns on one loss.  count_of is the count of one compile,
    counted_compile() by default.

    Returns:
        The count and "", the count -1 and the error of a compile that fails,
        None and "" on a host with no exact counter, or None and the counts
        when the compiles hold no two counts that agree

    Complexity: two compiles when the first two agree, and STABLE_COUNT_RUNS
    of assay.core.meter at most.
    """
    from assay.core import meter

    def count_once() -> int | None:
        """Count one compile, and raise CompileFailure for a compile that fails."""
        count, error = count_of(command, directory)
        if count is not None and count < 0:
            raise CompileFailure(error)
        return count

    try:
        count, counts = meter.stable_count(count_once)
    except CompileFailure as failure:
        return -1, str(failure)
    if count is None and counts:
        return None, (f"no two of {len(counts)} counts agree within {meter.COUNT_AGREEMENT:.1%} or "
                      f"{meter.COUNT_AGREEMENT_FLOOR} instructions: {list(counts)}")
    return count, ""


class ProbeError(Exception):
    """A compile of a probe that fails for a reason other than the operation limit."""


def fits(directory: str, command: list[str], limit: int) -> bool:
    """Compile under one operation limit: True when the probe compiles, False when it meets the limit."""
    try:
        done = subprocess.run([*command, f"{LIMIT_PREFIX}{limit}"], cwd=directory, capture_output=True, text=True,
                              timeout=COMPILE_S, check=False)
    except subprocess.TimeoutExpired as error:
        raise ProbeError(f"the compile ran for more than {COMPILE_S} s") from error
    if done.returncode == 0:
        return True
    if LIMIT_WORD in done.stderr:
        return False
    raise ProbeError(done.stderr[-4000:])


# The answers of fits() for some commands, each with its limit, in their order.  The compiles run at the same time.
FitsEach = Callable[[Sequence[tuple[list[str], int]]], list[bool]]


def next_limits(low: int, high: int | None) -> list[int]:
    """Return the limits of one step of the search, at most JOBS of them, in ascending order (the operations).

    The probe meets the limit low, and it fits at high.  The limits then divide the range between them.  With no high,
    the limits are above low at growing distances, from a 1024th part of low to 16 times low.  So a count that moved by
    a small part and a count that is many times larger both need few steps.
    """
    if high is None:
        return sorted({low + max(1, 16 * low >> shift) for shift in range(0, 2 * JOBS, 2)})
    return sorted({low + (high - low) * part // (JOBS + 1) for part in range(1, JOBS + 1)} - {low})


def operation_count(fits_each: FitsEach, command: list[str], hint: int) -> int:
    """Return the smallest operation limit at which the probe compiles, from a search that starts at the hint.

    The search keeps a limit that the probe meets at low and a limit at which it fits at high.  No limit is zero, and
    the search treats zero as a limit that each probe meets.  Complexity: two compiles when the count is the hint, else
    about log(N) / log(JOBS + 1) steps more for the count N, each with at most JOBS compiles.
    """
    low, high = 0, None
    limits = [limit for limit in (hint - 1, hint) if limit > 0]
    while high is None or high - low > 1:
        for limit, is_fit in zip(limits, fits_each([(command, limit) for limit in limits]), strict=True):
            if is_fit:
                high = limit if high is None else min(high, limit)
            else:
                low = max(low, limit)
        limits = next_limits(low, high)
    return high


def plain_command(command: list[str]) -> list[str]:
    """Return the compile under the plain flags (the operations)."""
    return [word for word in command if not word.startswith(PLAIN_DROPPED)] + [PLAIN_ADDED]


def read_kept_count(path: Path) -> int | None:
    """Return the count that an earlier run found in this build, or None for no file or a damaged one (the operations)."""
    try:
        text = path.read_text(encoding="ascii").strip()
    except (OSError, UnicodeDecodeError):
        return None
    return int(text) if text.isdecimal() and int(text) > 0 else None


def judge_operations(fits_each: FitsEach, command: list[str], name: str, stated: int, kept_file: Path) -> bool:
    """Compare the operations of a probe under the flags of this build and under the plain flags (the operations).

    Args:
        fits_each: The compiles of the probe at some limits
        command: The compile of the probe
        name: The file name of the probe
        stated: The count of the line of the probe
        kept_file: The file of the build with the count of an earlier run
    """
    own = [word for word in command if not word.startswith(LIMIT_PREFIX)]
    plain = plain_command(own)
    kept = read_kept_count(kept_file)
    hint = stated if kept is None else kept
    limits = [(words, limit) for words in (own, plain) for limit in (hint, hint - 1) if limit > 0]
    try:
        if hint > 1 and fits_each(limits) == [True, False, True, False]:
            count = plain_count = hint
        else:
            count = operation_count(fits_each, own, hint)
            plain_count = operation_count(fits_each, plain, count)
    except ProbeError as error:
        print(f"check_ceilings: {name} does not compile: {error}")
        return False
    if count != kept:
        kept_file.parent.mkdir(exist_ok=True)
        kept_file.write_text(f"{count}\n", encoding="ascii")
    moved = "" if count == stated else f"; the line says {stated}, so write '// operations: {count}'"
    if count != plain_count:
        print(f"check_ceilings: {name}: {count} operations under the flags of this build and {plain_count} "
              f"under the plain flags, so a verdict at the operation limit depends on the build{moved}")
        return False
    print(f"check_ceilings: {name}: {count} operations, the same under the plain flags{moved}")
    return True


def selftest() -> int:
    """Check the search and the verdict of the operations with planted counts, and with no compile (SEARCH_CASES)."""
    failures = 0

    def expect(label: str, holds: bool) -> None:
        """Print one case, and count a case that does not hold."""
        nonlocal failures
        failures += int(not holds)
        print(f"check_ceilings: {'ok  ' if holds else 'FAIL'} {label}")

    def planted(own: int, plain: int, sizes: list[int]) -> FitsEach:
        """Return the compiles of a probe with two counts, which note the size of each step."""

        def fits_each(asked: Sequence[tuple[list[str], int]]) -> list[bool]:
            """Answer each limit from the count of its flags."""
            sizes.append(len(asked))
            return [limit >= (plain if PLAIN_ADDED in words else own) for words, limit in asked]

        return fits_each

    for hint, count, steps in SEARCH_CASES:
        sizes: list[int] = []
        found = operation_count(planted(count, count, sizes), ["g++"], hint)
        expect(f"the search from {hint} finds {count} in {len(sizes)} steps, at most {steps}, with at most {JOBS} "
               f"compiles in a step: {found}", found == count and len(sizes) <= steps and max(sizes) <= JOBS)
    with tempfile.TemporaryDirectory() as scratch:
        kept_file = Path(scratch) / KEPT_DIRECTORY / "probe.operations"
        # The counts under the two flags, the stated count, the steps of the run, the verdict, and the kept count.
        runs = (
            ("a probe with a stale line", 426311, 426311, 423773, None, True),
            ("the next run of that probe, from the kept count", 426311, 426311, 423773, 1, True),
            ("a probe whose sanitizer counts more", 440000, 426311, 426311, None, False),
            ("a probe of two operations with a stale kept count", 2, 2, 2, None, True),
        )
        for label, own, plain, stated, steps, verdict in runs:
            sizes = []
            is_same = judge_operations(planted(own, plain, sizes), ["g++"], "probe.cpp", stated, kept_file)
            expect(f"{label} has the verdict {is_same} after {len(sizes)} steps, and the build keeps its count",
                   is_same == verdict and steps in (None, len(sizes)) and read_kept_count(kept_file) == own)
        for text in ("", "many", "0", "-5"):
            kept_file.write_text(text, encoding="ascii")
            expect(f"the kept text {text!r} is no count", read_kept_count(kept_file) is None)
    return FAILED if failures else OK


def main(argv: list[str]) -> int:
    """Compile each probe, and judge its count against its ceiling (the probes) and its operations."""
    if argv == ["--selftest"]:
        return selftest()
    if len(argv) not in (2, 3) or (len(argv) == 3 and argv[2] != "--measure"):
        print(__doc__.splitlines()[2], file=sys.stderr)
        return USAGE
    build, root = Path(argv[0]).resolve(), Path(argv[1]).resolve()
    is_measure = len(argv) == 3
    sys.path.insert(0, str(root / "utils"))
    found = reference_command(build)
    if found is None:
        print(f"check_ceilings: the compile database of {build} has no {REFERENCE_UNIT}, so the check skips")
        return SKIPPED
    with ThreadPoolExecutor(max_workers=JOBS) as pool:
        return judge(pool, build, found, is_measure)


def judge(pool: Executor, build: Path, reference: tuple[list[str], str, str], is_measure: bool) -> int:
    """Compile the probes in a pool, judge each count, and return the exit of the check.

    Args:
        pool: The threads of the compiles.  Each thread opens a counter of its own compiles only
        build: The build directory
        reference: The words, the working directory and the source of the compile of REFERENCE_UNIT
        is_measure: Print each count, and judge no ceiling
    """
    words, directory, source = reference

    def fits_each(asked: Sequence[tuple[list[str], int]]) -> list[bool]:
        """Compile each command under its limit in the pool."""
        return list(pool.map(lambda item: fits(directory, *item), asked))

    failures = 0
    probes = sorted(Path(__file__).resolve().parent.glob("probe_*.cpp"))
    counts = {probe: pool.submit(counted_compile, probe_command(words, source, probe), directory) for probe in probes}
    for probe in probes:
        operations = OPERATIONS_LINE.search(probe.read_text(encoding="utf-8"))
        if operations is not None and not is_measure:
            kept_file = build / KEPT_DIRECTORY / f"{probe.stem}.operations"
            failures += int(not judge_operations(fits_each, probe_command(words, source, probe), probe.name,
                                                 int(operations.group(1)), kept_file))
    for probe in probes:
        measured = MEASURED_LINE.search(probe.read_text(encoding="utf-8"))
        if measured is None and not is_measure:
            print(f"check_ceilings: {probe.name} has no line '// measured: N G instructions'")
            failures += 1
            continue
        count, error = counts[probe].result()
        if count is None:
            print("check_ceilings: the host gives no exact instruction counter, so the check skips")
            return SKIPPED
        if count < 0:
            print(f"check_ceilings: {probe.name} does not compile: {error}")
            failures += 1
            continue
        if is_measure or measured is None:
            print(f"check_ceilings: {probe.name}: {count / GIGA:.3f} G instructions")
            continue
        ceiling = CEILING_FACTOR * float(measured.group(1))
        is_over = count / GIGA > ceiling
        print(
            f"check_ceilings: {probe.name}: {count / GIGA:.3f} G instructions, ceiling {ceiling:.3f} G "
            f"({CEILING_FACTOR:g} x {measured.group(1)} G){'  ABOVE THE CEILING' if is_over else ''}"
        )
        failures += int(is_over)
    return FAILED if failures else OK


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

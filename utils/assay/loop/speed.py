"""speed — compare the benches of a build with the ones of main, and refuse a slower row (`loop speed BUILD_DIR`).

The programs
    crucible_speed_program() of cmake/SpeedPrograms.cmake builds a bench for
    the preset release-v3.  It links the objects of the bench ORDERS times,
    each time with another order of the sections.  The order alone moves a row
    of a few ns by up to 25 %, and it does so in each run.  So two programs
    with one order each cannot tell a slower code from an unlucky order.  The
    file PROGRAMS of the build names each bench with its count of cores.

The compare
    One pair is a run of main and a run of the build, with the same number of
    the order, on the same cores.  The two sides change their turn from pair
    to pair.  After STEP pairs, the bench passes when no median of a row is
    past its limit of LIMITS_PCT, 5 % for the p50 and 10 % for the p99.  Else
    more pairs run, up to ORDERS pairs.  Then a row refuses the build when
    both hold:
      - Its median is past the limit.
      - The runs of the build are slower than the ones of main by more than the
        noise.  The rank test of Mann and Whitney gives the chance of such an
        order of the runs for two equal programs, and CHANCE bounds it.
    With a noise of 4 %, the test finds a loss of 10 % in 9 of 10 cases, and
    a loss of 6 % in about 4 of 10.  The p99.9 and the longest pause change too
    much from run to run, so no limit holds them.

    A run on a core that the host took away counts for no row, as in an A/B
    of `loop bench`.  A row with fewer than STEP pairs is not measured, and a
    line names it.

The programs of main
    The gate keeps the programs of a landed build in the cache STORE
    (keep_programs()), after the move of main.  The file RESULT of the build
    names each bench that passed, and the gate removes it before each run.  So
    the gate keeps no program of a change that did not land, and a change that
    no compare measured counts in the next one.  A bench with the code of the
    kept one needs no run.

The exceptions
    A row can become slower only with the words of the owner.  A line of
    EXCEPTIONS has the form

        BENCH | ROW | p50 or p99 | PERCENT | the owner, DATE: WORDS

    and it raises the limit of the row one time.  The kept programs hold the
    lines that main had then, and such a line does not count again.

Usage
    loop speed BUILD_DIR [--landing] [--program NAME]

    With --landing, the command is the test speed_beside_main.  It runs only
    in a landing, which gives the variable LANDING_VARIABLE, because a branch
    on an older main can lack a gain of main.  Exit 0 when no row is slower, 1
    for a slower row or a bench that fails, 2 for a usage error, and 77 when
    nothing ran: no programs of main are kept, or other benches held the
    reserved cores for WAIT_LIMIT_S.

`guard selftest tests.loop.test_speed` does a test of the module.
"""

import contextlib
import fcntl
import functools
import json
import math
import os
import shutil
import statistics
import sys
import tempfile
import time
from collections.abc import Callable, Iterator, Mapping, Sequence
from concurrent import futures
from dataclasses import dataclass, replace
from pathlib import Path

from assay.core import cache, cli, paths, proc
from assay.core import report as check_report
from assay.core.exit import ExitCode
from assay.loop import bench, bench_compare, bench_record, cells
from assay.readers import elf

VOICE = "loop speed"
# The directory of the programs in a build, and its two files: the names of the benches, and the result of the compare.
DIRECTORY = "speed"
PROGRAMS = "programs.txt"
RESULT = "result.json"
EXCEPTIONS = Path("utils/speed-exceptions.txt")
# The cache with the programs of main, and the lock of its readers and its writer.
STORE = "speed"
STORE_LOCK = "speed.lock"
# The variable that the gate gives to the tests of a landing.
LANDING_VARIABLE = "CRUCIBLE_LANDING"
# The links of each bench, each with another order of its sections, and the pairs between two looks (the compare).
ORDERS = 9
STEP = 3
# The most that two equal programs refuse a row by chance (the compare).
CHANCE = 0.001
# The most that the median of a row can be slower than main, in percent.
LIMITS_PCT: dict[str, float] = {"p50": 5.0, "p99": 10.0}
# The time that a bench waits for reserved cores, and the time limit of one bench with all its pairs, in seconds.
WAIT_LIMIT_S = 240.0
PROGRAM_LIMIT_S = 1500.0
EXCEPTION_FIELDS = 5
PERCENT = 100.0


class SpeedError(Exception):
    """An input of the command does not read: the list of the benches, the exceptions, or a kept program."""


class CoresHeld(Exception):
    """Other benches held the reserved cores for WAIT_LIMIT_S."""


@dataclass(frozen=True, slots=True)
class Bench:
    """One bench of a build: its name, and the count of the cores that a run takes."""

    name: str
    cores: int

    def program(self, directory: Path, order: int) -> Path:
        """Return the program of one order of the sections, from 1 to ORDERS."""
        return directory / f"{self.name}.{order}"


@functools.lru_cache(maxsize=None)
def orders_of(wrong: int, main: int, build: int) -> int:
    """Return the count of the orders of the runs of two sides in which exactly `wrong` pairs of a run of main and a run
    of the build have the slower run on the side of main.

    Complexity: one entry for each value of the three counts, at most ORDERS**4.
    """
    if wrong < 0:
        return 0
    if main == 0 or build == 0:
        return int(wrong == 0)
    return orders_of(wrong - build, main - 1, build) + orders_of(wrong, main, build - 1)


def chance_of(main: Sequence[float], build: Sequence[float]) -> float:
    """Return the chance that two equal programs give runs of the build that are as much slower as these (the rank test
    of Mann and Whitney, one side).  Two equal times count for main."""
    wrong = sum(first >= second for first in main for second in build)
    orders = sum(orders_of(count, len(main), len(build)) for count in range(wrong + 1))
    return orders / math.comb(len(main) + len(build), len(main))


@dataclass(frozen=True, slots=True)
class Row:
    """One number of one row of a bench over the pairs: the values of main and the values of the build, in ns."""

    name: str
    kind: str
    main: tuple[float, ...]
    build: tuple[float, ...]

    def change_pct(self) -> float:
        """Return the change of the median from main to the build, in percent."""
        return bench_compare.change_pct(statistics.median(self.main), statistics.median(self.build))

    def is_slower(self, limit_pct: float) -> bool:
        """True when the median is past the limit, and the runs of the build are slower by more than the noise."""
        return self.change_pct() > limit_pct and chance_of(self.main, self.build) <= CHANCE

    def line(self) -> str:
        """Return the text of the row for a person."""
        return (
            f"{self.name}: {self.kind} {statistics.median(self.main):.1f} ns on main, "
            f"{statistics.median(self.build):.1f} ns here, {self.change_pct():+.1f} %"
        )


@dataclass(frozen=True, slots=True)
class Exceptions:
    """The lines of the exceptions that count now: the limit of a row by the bench, the row and the kind."""

    limits: Mapping[tuple[str, str, str], float]

    def limit_of(self, bench_name: str, row: Row) -> float:
        """Return the limit of a row in percent: the one of its exception, or the one of its kind."""
        return self.limits.get((bench_name, row.name, row.kind), LIMITS_PCT[row.kind])


# ── The inputs ─────────────────────────────────────────────────────────────


def read_benches(directory: Path) -> tuple[Bench, ...]:
    """Return the benches of the programs in a directory, in the order of its file PROGRAMS.

    Raises:
        SpeedError: If the file is absent, or a line is no name with a count of cores
    """
    path = directory / PROGRAMS
    try:
        lines = path.read_text(encoding="utf-8").splitlines()
    except OSError as problem:
        raise SpeedError(f"{path} does not read, and only a build of the preset release-v3 has it: {problem}") from None
    found = []
    for line in lines:
        words = line.split()
        if len(words) != 2 or not words[1].isdigit() or int(words[1]) < 1:
            raise SpeedError(f"{path}: the line {line!r} is no name of a bench with a count of cores")
        found.append(Bench(words[0], int(words[1])))
    return tuple(found)


def exception_lines(text: str) -> tuple[str, ...]:
    """Return each line of the exceptions that is no comment and not empty."""
    return tuple(line.strip() for line in text.splitlines() if line.strip() and not line.startswith("#"))


def read_exceptions(text: str, used: Sequence[str]) -> Exceptions:
    """Return the exceptions of a text that are not in the lines `used` of main (the exceptions).

    Raises:
        SpeedError: If a line has not the five fields, a known kind, a percent above the limit, or the owner's words
    """
    limits: dict[tuple[str, str, str], float] = {}
    for line in exception_lines(text):
        fields = [field.strip() for field in line.split("|", EXCEPTION_FIELDS - 1)]
        if len(fields) != EXCEPTION_FIELDS or fields[2] not in LIMITS_PCT:
            raise SpeedError(f"{EXCEPTIONS}: the line {line!r} has not the form BENCH | ROW | p50 or p99 | PERCENT | WORDS")
        if not fields[4].startswith("the owner, ") or ": " not in fields[4]:
            raise SpeedError(f"{EXCEPTIONS}: the line {line!r} does not give the words of the owner with their date")
        try:
            percent = float(fields[3])
        except ValueError:
            percent = 0.0
        if percent <= LIMITS_PCT[fields[2]]:
            raise SpeedError(f"{EXCEPTIONS}: the percent of the line {line!r} is not above {LIMITS_PCT[fields[2]]:g}")
        if line not in used:
            limits[fields[0], fields[1], fields[2]] = percent
    return Exceptions(limits)


# ── The compare ────────────────────────────────────────────────────────────


def rows_of(pairs: Sequence[bench_compare.Pair]) -> list[Row]:
    """Return each number of each row over the clean pairs of a bench (the compare).

    A row of only one side gives no pair, so a new row and a removed row do not compare.
    """
    result = bench_compare.AbResult(tuple(pairs))
    found = []
    for name in sorted(result.names()):
        kept = result.clean_pairs(name)
        for kind in LIMITS_PCT if kept else ():
            sides = [tuple(bench_record.copy_number(pair[side], kind) for pair in kept) for side in (0, 1)]
            found.append(Row(name, kind, sides[0], sides[1]))
    return found


def compare(
    run_one: Callable[[str, int], bench_record.RunRecord], limit_of: Callable[[Row], float]
) -> tuple[list[bench_compare.Pair], list[Row]]:
    """Run pairs until no median is past its limit or ORDERS pairs ran, and return the pairs with the slower rows.

    `run_one` runs the side "main" or "build" one time with an order of the sections.  A run that gives no reports
    ends the compare, because each further run would end the same way.

    Raises:
        SpeedError: If a program ends with an error or prints no reports
    """
    pairs: list[bench_compare.Pair] = []
    past: list[Row] = []
    while len(pairs) < ORDERS:
        for order in range(len(pairs) + 1, len(pairs) + STEP + 1):
            sides = ("main", "build") if order % 2 else ("build", "main")
            records = {side: run_one(side, order) for side in sides}
            for side, record in records.items():
                if bench_record.is_final(record):
                    raise SpeedError(f"the run {record.run} of {side} gives no rows: {'; '.join(record.reasons)}")
            pairs.append((records["main"], records["build"]))
        past = [row for row in rows_of(pairs) if len(row.main) >= STEP and row.change_pct() > limit_of(row)]
        if not past:
            break
        names = ", ".join(f"{row.name} ({row.kind} {row.change_pct():+.1f} %)" for row in past)
        check_report.write_line(f"{VOICE}: past the limit after {len(pairs)} pairs: {names}")
    return pairs, [row for row in past if row.is_slower(limit_of(row))]


def bounded_pause(limit_s: float) -> Callable[[float], None]:
    """Return a wait between two tries of a claim that raises CoresHeld after `limit_s`."""
    until = time.monotonic() + limit_s

    def pause(seconds: float) -> None:
        """Wait for the next try, or stop the claim."""
        if time.monotonic() > until:
            raise CoresHeld
        time.sleep(seconds)

    return pause


def measure(item: Bench, main: Path, build: Path, exceptions: Exceptions) -> int:
    """Compare one bench with the one of main on reserved cores, print its rows, and return the exit (the compare).

    Raises:
        CoresHeld: If other benches held the cores
        SpeedError: If a program ends with an error or prints no reports
        bench.BenchError: If the host refuses the claim
    """
    settings = bench.Settings.from_environment()
    hooks = replace(bench.HOST_HOOKS, pause=bounded_pause(WAIT_LIMIT_S))
    roots = bench.Roots(bench.lock_dir_of(paths.REPO_ROOT))
    with bench.claimed(settings, bench.CoreCount(item.cores), roots, hooks) as where:
        bench.announce(where)
        rounds = bench.Rounds(where, span=2)

        def run_one(side: str, order: int) -> bench_record.RunRecord:
            """Run the program of one side with one order of its sections."""
            program = item.program(main if side == "main" else build, order)
            words = (str(program), *bench.host_profile_words(os.environ))
            return rounds.run(words, item.name, program, paths.REPO_ROOT, f"{side}, order {order}")

        pairs, slower = compare(run_one, lambda row: exceptions.limit_of(item.name, row))
    rows = rows_of(pairs)
    for row in rows:
        check_report.write_line(f"{VOICE}: {item.name}: {row.line()}")
    unmeasured = sorted({row.name for row in rows if len(row.main) < STEP})
    if unmeasured:
        check_report.write_line(f"{VOICE}: {item.name}: not measured, too few clean pairs: {', '.join(unmeasured)}")
    for row in slower:
        check_report.write_line(
            f"{VOICE}: REFUSED, {item.name}: {row.line()} over {len(row.build)} runs of each side.  Two equal programs "
            f"give such runs with a chance of {chance_of(row.main, row.build):.5f}",
            is_error=True,
        )
    if len(unmeasured) == len({row.name for row in rows}):
        return ExitCode.SKIPPED
    return ExitCode.FINDINGS if slower else ExitCode.OK


# ── The programs of main ───────────────────────────────────────────────────


@contextlib.contextmanager
def held_store(store: Path) -> Iterator[None]:
    """Hold the lock of the store for the block, which only copies files."""
    with open(store / STORE_LOCK, "a", encoding="ascii") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        yield


def taken_programs(store: Path, into: Path) -> dict[str, dict[str, object]]:
    """Copy the programs of main into a directory, and return the facts of each bench: its commit, its digest and the
    lines of the exceptions that main had."""
    facts: dict[str, dict[str, object]] = {}
    with held_store(store):
        for path in sorted(store.glob("*.json")):
            facts[path.stem] = json.loads(path.read_text(encoding="utf-8"))
            for order in range(1, ORDERS + 1):
                shutil.copy2(store / f"{path.stem}.{order}", into / f"{path.stem}.{order}")
    return facts


def digest_of(item: Bench, directory: Path) -> str:
    """Return the digest of the loaded parts of the first program of a bench.

    Raises:
        SpeedError: If the program does not read
    """
    try:
        return cells.loaded_digest(item.program(directory, 1))
    except (OSError, elf.ElfError) as problem:
        raise SpeedError(f"the program of {item.name} does not read: {problem}") from None


def forget_result(build: Path) -> None:
    """Remove the result of an earlier compare of a build, so that keep_programs() reads only the one of this run."""
    (build / DIRECTORY / RESULT).unlink(missing_ok=True)


def keep_programs(build: Path, root: Path, commit: str) -> str:
    """Keep the programs of a landed build as the ones of main, and return a line for a person or "" (the programs of
    main).

    A run with no compare, such as one of a change of a text, keeps nothing.  Complexity: one copy of each program.
    """
    directory, store = build / DIRECTORY, cache.cache_root(STORE)
    if store is None or not (directory / RESULT).is_file():
        return ""
    try:
        text = root.joinpath(EXCEPTIONS).read_text(encoding="utf-8")
        passed: dict[str, str] = json.loads((directory / RESULT).read_text(encoding="utf-8"))
        left = []
        with held_store(store):
            for item in read_benches(directory):
                digest, facts = digest_of(item, directory), store / f"{item.name}.json"
                if passed.get(item.name) != digest:
                    left.append(item.name)
                    continue
                for order in range(1, ORDERS + 1):
                    cache.write_atomic(store / f"{item.name}.{order}", item.program(directory, order).read_bytes())
                    (store / f"{item.name}.{order}").chmod(0o755)
                kept = {"commit": commit, "digest": digest, "exceptions": exception_lines(text)}
                cache.write_atomic(facts, json.dumps(kept, indent=1).encode("utf-8"))
    except (OSError, ValueError, SpeedError) as problem:
        return f"{VOICE}: the programs of main are not kept, so the next compare reads the ones before: {problem}"
    if not left:
        return ""
    return f"{VOICE}: no compare measured {', '.join(left)}, so the next landing compares with the programs before"


# ── The command ────────────────────────────────────────────────────────────


def child_of(build: Path, main: Path, item: Bench) -> tuple[int, str]:
    """Run the compare of one bench in a process of its own, and return its exit and its output."""
    command = [sys.executable, str(paths.REPO_ROOT / "utils/bin/loop"), "speed", str(build)]
    words = [*command, "--program", item.name, "--main", str(main)]
    done = proc.run(proc.Command(words, timeout_s=PROGRAM_LIMIT_S, stderr=proc.Output.MERGE))
    return done.exit, done.out


def compare_build(build: Path, store: Path) -> int:
    """Compare each bench of a build with the one of main, and return the exit (the compare).

    The benches run at the same time, each on cores of its own.  The result of the build names the digest of each
    bench that passed.  A bench that main does not have passes with no run.

    Raises:
        SpeedError: If an input does not read
    """
    directory = build / DIRECTORY
    forget_result(build)
    benches = read_benches(directory)
    passed: dict[str, str] = {}
    states: list[int] = []
    with tempfile.TemporaryDirectory(prefix="speed-", dir=cache.work_root()) as scratch:
        main = Path(scratch)
        facts = taken_programs(store, main)
        changed = []
        for item in benches:
            passed[item.name] = digest = digest_of(item, directory)
            if item.name not in facts:
                check_report.write_line(f"{VOICE}: {item.name}: this host keeps no program of main, so nothing compares")
            elif facts[item.name].get("digest") == digest:
                check_report.write_line(f"{VOICE}: {item.name}: the same code as main")
            else:
                changed.append(item)
        for name, kept in facts.items():
            (main / f"{name}.json").write_text(json.dumps(kept), encoding="utf-8")
        with futures.ThreadPoolExecutor(max_workers=max(1, len(changed))) as pool:
            started = {item: pool.submit(child_of, build, main, item) for item in changed}
            for item, job in started.items():
                status, output = job.result()
                check_report.write_line(output.rstrip("\n"))
                states.append(status)
                if status != ExitCode.OK:
                    del passed[item.name]
    cache.write_atomic(directory / RESULT, json.dumps(passed, indent=1).encode("utf-8"))
    if any(status not in (ExitCode.OK, ExitCode.SKIPPED) for status in states):
        return ExitCode.FINDINGS
    return ExitCode.SKIPPED if ExitCode.SKIPPED in states or not facts else ExitCode.OK


def compare_one(build: Path, main: Path, name: str) -> int:
    """Compare one bench of a build with the program of main in a directory, and return the exit."""
    item = next((item for item in read_benches(build / DIRECTORY) if item.name == name), None)
    if item is None:
        raise SpeedError(f"the build has no bench {name}")
    facts = json.loads((main / f"{name}.json").read_text(encoding="utf-8"))
    text = paths.REPO_ROOT.joinpath(EXCEPTIONS).read_text(encoding="utf-8")
    check_report.write_line(f"{VOICE}: {name}: compare with main {str(facts['commit'])[:10]}")
    try:
        return measure(item, main, build / DIRECTORY, read_exceptions(text, facts["exceptions"]))
    except CoresHeld:
        check_report.write_line(
            f"{VOICE}: {name}: not measured, because other benches held the reserved cores for {WAIT_LIMIT_S:.0f} s"
        )
        return ExitCode.SKIPPED


def main(argv: list[str]) -> int:
    """Compare the benches of a build with the ones of main (the docstring of the module gives the exits)."""
    parser = cli.parser(VOICE, "compare the benches of a build with the ones of main, and refuse a slower row")
    parser.add_argument("build_dir", metavar="BUILD_DIR", type=Path, help="a build of the preset release-v3")
    parser.add_argument("--landing", dest="is_landing", action="store_true", help="run only in a landing")
    parser.add_argument("--program", metavar="NAME", default="", help="compare only this bench")
    parser.add_argument("--main", type=Path, metavar="DIR", help="the directory of the programs of main; with --program")
    options = parser.parse_args(argv)
    build: Path = options.build_dir.resolve()
    if options.is_landing and not os.environ.get(LANDING_VARIABLE):
        check_report.write_line(f"{VOICE}: this test runs only in a landing.  By hand: loop speed {build}")
        return ExitCode.SKIPPED
    if bool(options.program) != (options.main is not None):
        parser.error("give --program and --main together")
    try:
        if options.program:
            return compare_one(build, options.main, options.program)
        store = cache.cache_root(STORE)
        if store is None:
            check_report.write_line(f"{VOICE}: the caches are off, so no programs of main are kept")
            return ExitCode.SKIPPED
        return compare_build(build, store)
    except (SpeedError, bench.BenchError, bench_record.RecordError, proc.ToolFailed, OSError, ValueError) as problem:
        check_report.write_line(f"{VOICE}: {problem}", is_error=True)
        return ExitCode.FINDINGS

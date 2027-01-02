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
    past its limit of LIMITS_PCT, 5 % for the p50 and 10 % for the p99, and no
    row lacks clean runs more on the side of the build.  Else more pairs run,
    up to ORDERS pairs.  Then a row is slower when both hold:
      - Its median is past the limit.
      - The runs of the build are slower than the ones of main by more than the
        noise.  The rank test of Mann and Whitney gives the chance of such an
        order of the runs for two equal programs, and CHANCE bounds it.
    A landing compares more than a hundred numbers, so one of them can look
    slower by chance.  So when a row is slower after ORDERS pairs, each order runs
    a second time, with the two sides in the other turn.  A row refuses the build
    when it is slower over all LOOKS times ORDERS pairs.
    The clock moves in steps, such as 10 ns on a host whose TSC counts from a
    clock of 100 MHz.  A sample of 16 calls of 8 ns then moves in steps of 7.5 %, and
    two medians one step apart can come from two almost equal times.  So one step
    comes off the median of the build before the limit judges it.
    A row also refuses the build when the runs of main are clean and the ones of
    the build are not, with a chance below CHANCE too.  A body that sleeps now
    gives such runs.
    With a noise of 4 %, the test finds a loss of 10 % of a p50 in 8 of 10
    cases, and a loss of 6 % in 2 of 10.  Two equal programs get a refusal in 2 of
    100,000 cases, and with one look they would get 28.  The p99.9 and the longest
    pause change too much from run to run, so no limit holds them.

    Some small losses in a row pass, each below the limit.  So each bench also
    runs beside an older main, of at most EARLIER_DAYS days, with the limits
    times EARLIER_FACTOR.  One group is then three runs: main, the build and
    the older main.  A bench whose older program is the one of main has no such
    run.

    A run on a core that the host took away counts for no row, as in an A/B
    of `loop bench`.  A row with fewer than STEP pairs is not measured, and a
    line names it.  A row past its limit with fewer than NEEDED pairs is not
    decided.  Its bench then keeps the programs of main, so the next landing
    compares with them again.  A line names each row that main has and the
    build does not.

The cores
    The compare takes each reserved core of the host in one claim, so no other
    claim runs beside it (assay.loop.bench_groups).  When another claim holds a
    core, the benches that fit in one L3 group run on the first group with no
    other claim, and the larger ones then wait for the whole host.  So a long
    claim in one group does not stop the compare.  The two claims together wait
    for at most WAIT_LIMIT_S, and then the rest is not measured.  While a claim of
    the compare waits, no other claim starts (Turn.AT_ONCE of
    assay.loop.bench_line).  A landing whose change can change a bench also books
    the cores at its start (booked_cores()).  Until the compare is done, other
    claims then hold them for some minutes at most.  A landing keeps no program of a bench that was not measured, so the next landing
    compares with the programs before, and no slower row gets lost.

    The benches run in turns.  The ones of one turn run at the same time, each
    on a part of the claim, and in one L3 group when the group has room.  So the
    rows of a turn share the L3 caches with the other benches of the turn, and a
    row can be slower than in a claim of its own.  The two sides of a bench
    change their turn on the same cores, so the other benches of the turn
    disturb the two sides alike, and only the noise is larger.  A number of a
    row for a person comes from `loop bench`, and not from here.

One slow program
    A row can also be slow in one program file alone, in each of its runs.  One
    program of bench_worker_pool had 361 ns at the p99 of the row `pool 1
    workers first map`, and three copies of the file had 260 to 270 ns.  The
    copies have the same code at the same addresses, so the place of the pages
    of the file in memory gives such a price, and no code does.  So when one
    order stands alone, copy its program with cp, and run the program and its
    copies in turns on the same cores.  When the copies are fast, the code is
    not slower.

The kept verdict
    The gate runs a red test some more times, and one green run would clear a
    refusal.  So a pass and a refusal stand in the cache VERDICTS under the
    programs of each side, and the same programs give the same answer with no
    run.  With --fresh, the command reads no kept verdict.

The programs of main
    The gate keeps the programs of a landed build in the cache STORE
    (keep_programs()), after the move of main.  The file RESULT of the build
    names its commit and each bench that passed, and the gate removes it before
    each run.  So the gate keeps no program of a change that did not land, and
    a change that no compare measured counts in the next one.  A kept program
    that does not run any more, or that does not compare after a change of the
    harness, is not measured, and the landing replaces it.  A bench with the code of the
    kept one needs no run.  The cache holds the older main beside main, each in
    a directory of its own (SETS).  A landing replaces the older programs of a
    bench when they are older than EARLIER_DAYS days.

The exceptions
    A row can become slower only with the words of the owner.  A line of
    EXCEPTIONS has the form

        BENCH | ROW | p50 or p99 | PERCENT | the owner, DATE: WORDS

    and it raises the limit of the row one time.  The kept programs hold the
    lines that main had then, and such a line does not count again beside them.
    So a line counts beside the older main until that one is replaced, and it
    must stay in the file for EARLIER_DAYS days.  Two lines of one row multiply.

Usage
    loop speed BUILD_DIR [--landing] [--fresh]

    With --landing, the command is the test speed_beside_main.  It runs only
    in a landing, which gives the variable LANDING_VARIABLE, because a branch
    on an older main can lack a gain of main.  Exit 0 when no row is slower, 1
    for a slower row or a bench that fails, 2 for a usage error, and 77 when a
    bench is not measured: this host keeps no program of main, or it gives no
    reserved cores for WAIT_LIMIT_S.

`guard selftest tests.loop.test_speed` does a test of the module.
"""

import contextlib
import fcntl
import functools
import hashlib
import json
import math
import os
import shutil
import statistics
import sys
import tempfile
import time
from collections.abc import Callable, Iterator, Mapping, Sequence
from dataclasses import dataclass, replace
from pathlib import Path
from typing import Any

from assay.core import cache, cli, paths, proc
from assay.core import report as check_report
from assay.core.exit import ExitCode
from assay.loop import bench, bench_compare, bench_groups, bench_line, bench_record, cells
from assay.readers import elf

ClaimOfHost = contextlib.AbstractContextManager[bench.Placement]

VOICE = "loop speed"
# The directory of the programs in a build, and its two files: the names of the benches, and the result of the compare.
DIRECTORY = "speed"
PROGRAMS = "programs.txt"
RESULT = "result.json"
EXCEPTIONS = Path("utils/speed-exceptions.txt")
# The cache with the programs of main, its directories for main and for the older main, and the lock of its readers and
# its writer (the programs of main).
STORE = "speed"
MAIN = "main"
EARLIER = "earlier"
SETS = (MAIN, EARLIER)
BUILD = "build"
STORE_LOCK = "speed.lock"
# The last lines of the output of a compare that ends with an error, which the command shows.
ERROR_LINES = 60
# The cache of the kept verdicts.
VERDICTS = "speed-verdicts"
# The variable that the gate gives to the tests of a landing.
LANDING_VARIABLE = "CRUCIBLE_LANDING"
# The links of each bench, each with another order of its sections, and the pairs between two checks (the compare).
ORDERS = 9
STEP = 3
# The most times that a compare runs each order (the compare).
LOOKS = 2
# The most that two equal programs refuse a row by chance (the compare).
CHANCE = 0.001
# The fewest clean pairs of a row that can refuse a build: the clearest order of fewer runs has a larger chance.
NEEDED = next(count for count in range(1, ORDERS + 1) if math.comb(2 * count, count) * CHANCE >= 1)
# The clean runs that a row of the build lacks beside main before more runs look for the reason.
LOST_RUNS = 2
# The most that the median of a row can be slower than main, in percent.
LIMITS_PCT: dict[str, float] = {"p50": 5.0, "p99": 10.0}
# The factor of these limits beside the older main, and the age at which a landing replaces that one, in days.
EARLIER_FACTOR = 2.0
EARLIER_DAYS = 14.0
DAY_S = 86_400.0
# The time that the benches of a compare wait for reserved cores, and the time limit of one bench with all its pairs, in
# seconds.
WAIT_LIMIT_S = 600.0
PROGRAM_LIMIT_S = 1500.0
# The time that one look at a running compare takes, in seconds.
POLL_S = 0.05
# The paths of a change that can change a program of the compare (booked_cores()).
PROGRAM_PREFIXES = ("include/", "src/", "bench/", "cmake/", "CMakeLists.txt", "CMakePresets.json")
EXCEPTION_FIELDS = 5
PERCENT = 100.0


class SpeedError(Exception):
    """An input of the command does not read: the list of the benches, the exceptions, or a kept program."""


class KeptError(Exception):
    """A kept program does not run any more, or its runs do not compare with the ones of the build."""


class CoresHeld(Exception):
    """Other benches held the reserved cores for WAIT_LIMIT_S."""


Group = Mapping[str, bench_record.RunRecord]


@dataclass(frozen=True, slots=True)
class Bench:
    """One bench of a build: its name, and the count of the cores that a run takes."""

    name: str
    cores: int

    def program(self, directory: Path, order: int) -> Path:
        """Return the program of one order of the sections, from 1 to ORDERS."""
        return directory / f"{self.name}.{order}"


@functools.cache
def orders_of(wrong: int, main: int, build: int) -> int:
    """Return the count of the orders of the runs of two sides in which exactly `wrong` pairs of a run of main and a run
    of the build have the slower run on the side of main.

    Complexity: one entry for each value of the three counts, at most (LOOKS * ORDERS)**4.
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


def chance_of_drops(main: int, build: int, runs: int) -> float:
    """Return the chance that two equal programs give at most `build` clean runs of the build and the rest of the clean
    runs to main, with `runs` runs of each side (the exact test of Fisher, one side)."""
    clean = main + build
    ways = sum(math.comb(runs, count) * math.comb(runs, clean - count) for count in range(build + 1))
    return ways / math.comb(2 * runs, clean)


@dataclass(frozen=True, slots=True)
class Clean:
    """The clean runs of a row: the ones of main, the ones of the build, and the runs of each side."""

    main: int
    build: int
    runs: int

    def is_lost(self) -> bool:
        """True when the build has fewer clean runs than main by more than the noise."""
        return chance_of_drops(self.main, self.build, self.runs) <= CHANCE

    def is_doubtful(self) -> bool:
        """True when more runs can show that the build loses its clean runs."""
        return self.main - self.build >= LOST_RUNS


@dataclass(frozen=True, slots=True)
class Row:
    """One number of one row of a bench over the pairs: the values of one main and the values of the build, in ns.

    `beside` names the main: MAIN, or EARLIER for the older one.  A row with no clean pair has no values.  `step_ns` is
    the largest step of the clock of its runs, or 0 when no program gives it.
    """

    name: str
    kind: str
    main: tuple[float, ...]
    build: tuple[float, ...]
    beside: str = MAIN
    clean: Clean = Clean(0, 0, 0)
    step_ns: float = 0.0

    def change_pct(self) -> float:
        """Return the change of the median from main to the build, in percent, or 0 for a row with no values."""
        if not self.main:
            return 0.0
        return bench_compare.change_pct(statistics.median(self.main), statistics.median(self.build))

    def is_past(self, limit_pct: float) -> bool:
        """True when the median of the clean pairs is past the limit also with one step of the clock less (the compare).
        A row with no clean pair is not."""
        if not self.main:
            return False
        least = statistics.median(self.build) - self.step_ns
        return bench_compare.change_pct(statistics.median(self.main), least) > limit_pct

    def is_slower(self, limit_pct: float) -> bool:
        """True when the median is past the limit, and the runs of the build are slower by more than the noise.  True
        also when only the build has no clean runs."""
        return self.clean.is_lost() or (self.is_past(limit_pct) and chance_of(self.main, self.build) <= CHANCE)

    def refusal(self) -> str:
        """Return the reason of the refusal of the row."""
        if self.clean.is_lost():
            return (
                f"{self.name}: main has {self.clean.main} clean runs of {self.clean.runs}, and the build has "
                f"{self.clean.build}, so its body stops or sleeps now"
            )
        return (
            f"{self.line()} over {len(self.build)} runs of each side.  Two equal programs give such runs with a chance "
            f"of {chance_of(self.main, self.build):.5f}"
        )

    def line(self) -> str:
        """Return the text of the row for a person."""
        place = "on main" if self.beside == MAIN else "on the older main"
        return (
            f"{self.name}: {self.kind} {statistics.median(self.main):.1f} ns {place}, "
            f"{statistics.median(self.build):.1f} ns here, {self.change_pct():+.1f} %"
        )


@dataclass(frozen=True, slots=True)
class Compared:
    """The result of a compare: each row, the names of the rows that a main has and the build does not, by that main,
    and the limit of a row in percent."""

    rows: tuple[Row, ...]
    lost: Mapping[str, tuple[str, ...]]
    limit_of: Callable[[Row], float]

    def slower_rows(self) -> list[Row]:
        """Return each row that refuses the build, one time for a row that lost its clean runs."""
        slower = [row for row in self.rows if row.is_slower(self.limit_of(row))]
        first_kind = next(iter(LIMITS_PCT))
        return [row for row in slower if not row.clean.is_lost() or row.kind == first_kind]

    def open_rows(self) -> list[Row]:
        """Return each row past its limit with too few pairs for a decision."""
        return [row for row in self.rows if row.is_past(self.limit_of(row)) and len(row.main) < NEEDED]


@dataclass(frozen=True, slots=True)
class Exceptions:
    """The lines of the exceptions that count beside one main: the factor that the owner accepted for a row, by the
    bench, the row and the kind."""

    factors: Mapping[tuple[str, str, str], float]

    def limit_of(self, bench_name: str, row: Row) -> float:
        """Return the limit of a row in percent (the exceptions).

        Beside main, it is the one of the exception or the one of the kind, the larger.  Beside the older main, the
        usual limit comes on top of the exception, because other landings stand between the two.
        """
        usual = LIMITS_PCT[row.kind] / PERCENT
        factor = self.factors.get((bench_name, row.name, row.kind), 1.0)
        if row.beside == EARLIER:
            return ((1.0 + usual * EARLIER_FACTOR) * factor - 1.0) * PERCENT
        return max(usual, factor - 1.0) * PERCENT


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
    factors: dict[tuple[str, str, str], float] = {}
    for line in exception_lines(text):
        fields = [field.strip() for field in line.split("|", EXCEPTION_FIELDS - 1)]
        if len(fields) != EXCEPTION_FIELDS or fields[2] not in LIMITS_PCT:
            raise SpeedError(
                f"{EXCEPTIONS}: the line {line!r} has not the form BENCH | ROW | p50 or p99 | PERCENT | WORDS"
            )
        if not fields[4].startswith("the owner, ") or ": " not in fields[4]:
            raise SpeedError(f"{EXCEPTIONS}: the line {line!r} does not give the words of the owner with their date")
        try:
            percent = float(fields[3])
        except ValueError:
            percent = 0.0
        if percent <= LIMITS_PCT[fields[2]]:
            raise SpeedError(f"{EXCEPTIONS}: the percent of the line {line!r} is not above {LIMITS_PCT[fields[2]]:g}")
        if line not in used:
            row = (fields[0], fields[1], fields[2])
            factors[row] = factors.get(row, 1.0) * (1.0 + percent / PERCENT)
    return Exceptions(factors)


# ── The compare ────────────────────────────────────────────────────────────


def names_of(groups: Sequence[Group], side: str) -> set[str]:
    """Return the name of each row that a usable run of one side printed."""
    return {name for group in groups if group[side].is_usable for name in group[side].report_map()}


def rows_beside(groups: Sequence[Group], beside: str) -> list[Row]:
    """Return each number of each row that the build and one main have, over the clean pairs of the groups (the compare).

    A row with no clean pair has no values.
    """
    result = bench_compare.AbResult(tuple((group[beside], group[BUILD]) for group in groups))
    found = []
    for name in sorted(names_of(groups, beside) & names_of(groups, BUILD)):
        kept = result.clean_pairs(name)
        clean = [sum(group[side].clean_report(name) is not None for group in groups) for side in (beside, BUILD)]
        step_ns = max((bench_record.number_of(report, "step_ns") for pair in kept for report in pair), default=0.0)
        for kind in LIMITS_PCT:
            sides = [tuple(bench_record.copy_number(pair[side], kind) for pair in kept) for side in (0, 1)]
            found.append(
                Row(
                    name,
                    kind,
                    sides[0],
                    sides[1],
                    beside,
                    Clean(clean[0], clean[1], len(groups)),
                    step_ns,
                )
            )
    return found


def refuse_other_kinds(groups: Sequence[Group], mains: Sequence[str]) -> None:
    """Stop the compare when no run of one main can compare with a run of the build, such as after a change of the
    harness.

    Raises:
        KeptError: If each group gives the runs of one main and of the build two kinds (kind_refusals)
    """
    for side in mains:
        found = [bench_compare.kind_refusals(group[side], group[BUILD]) for group in groups]
        if all(found):
            raise KeptError(f"the programs of {side} and of the build do not compare: {'; '.join(found[-1])}")


def compare(
    run_one: Callable[[str, int], bench_record.RunRecord],
    limit_of: Callable[[Row], float],
    mains: Sequence[str] = (MAIN,),
) -> Compared:
    """Run groups until no median is past its limit and no row loses clean runs, or no row is slower after each order
    ran (the compare).

    A row that is slower then gets a second look: each order runs again, at most LOOKS times in total.  A group is one
    run of the build and one of each main of `mains`, and the next group runs in the turned order.
    `run_one` runs one side one time with an order of the sections.  A run that gives no reports ends the compare,
    because each further run would end the same way.

    Raises:
        SpeedError: If a program of the build ends with an error or prints no reports
        KeptError: If a program of a main does so, or its runs do not compare with the ones of the build
    """
    groups: list[Group] = []
    rows: list[Row] = []
    sides = (mains[0], BUILD, *mains[1:])
    while len(groups) < LOOKS * ORDERS:
        for number in range(len(groups), len(groups) + STEP):
            order = number % ORDERS + 1
            records = {side: run_one(side, order) for side in (sides[::-1] if number % 2 else sides)}
            for side, record in records.items():
                if bench_record.is_final(record):
                    problem = f"the run {record.run} of {side} gives no rows: {'; '.join(record.reasons)}"
                    raise SpeedError(problem) if side == BUILD else KeptError(problem)
            groups.append(records)
        refuse_other_kinds(groups, mains)
        rows = [row for side in mains for row in rows_beside(groups, side)]
        past = [row for row in rows if row.is_past(limit_of(row))]
        doubtful = sorted({f"{row.name} (fewer clean runs)" for row in rows if row.clean.is_doubtful()})
        if not past and not doubtful:
            break
        names = [f"{row.name} ({row.kind} {row.change_pct():+.1f} % beside {row.beside})" for row in past]
        check_report.write_line(f"{VOICE}: open after {len(groups)} groups: {', '.join([*names, *doubtful])}")
        if len(groups) % ORDERS == 0 and not any(row.is_slower(limit_of(row)) for row in rows):
            break
    lost = {side: tuple(sorted(names_of(groups, side) - names_of(groups, BUILD))) for side in mains}
    return Compared(tuple(rows), {side: names for side, names in lost.items() if names}, limit_of)


def shown(item: Bench, found: Compared) -> int:
    """Print the rows of a compare with each one that it could not measure, and return the exit (the compare)."""
    head = f"{VOICE}: {item.name}"
    for row in found.rows:
        if row.main:
            check_report.write_line(f"{head}: {row.line()}")
    for side, names in found.lost.items():
        check_report.write_line(f"{head}: {side} has these rows, and the build does not: {', '.join(names)}")
    few = sorted({row.name for row in found.rows if len(row.main) < STEP})
    if few:
        check_report.write_line(f"{head}: not measured, fewer than {STEP} clean pairs: {', '.join(few)}")
    for row in found.open_rows():
        check_report.write_line(
            f"{head}: not decided, past the limit with {len(row.main)} clean pairs, and {NEEDED} are necessary: {row.line()}"
        )
    refused = found.slower_rows()
    for row in refused:
        check_report.write_line(f"{VOICE}: REFUSED, {item.name}: {row.refusal()}", is_error=True)
    if refused:
        return ExitCode.FINDINGS
    is_empty = all(len(row.main) < STEP for row in found.rows)
    return ExitCode.SKIPPED if is_empty or found.open_rows() else ExitCode.OK


def bounded_pause(limit_s: float) -> Callable[[float], None]:
    """Return a wait between two tries of a claim that raises CoresHeld after `limit_s`."""
    until = time.monotonic() + limit_s

    def pause(seconds: float) -> None:
        """Wait for the next try, or stop the claim."""
        if time.monotonic() > until:
            raise CoresHeld(f"other benches held the reserved cores for {limit_s:.0f} s")
        time.sleep(seconds)

    return pause


def claim_of_host(count: int | None, limit_s: float) -> ClaimOfHost:
    """Return a claim of a compare: `count` cores, or each reserved core for None, with no other claim in their L3
    groups (the cores).

    The claim waits for at most `limit_s`, and then it raises CoresHeld.  With 0, it tries one time.
    """
    hooks = replace(bench.HOST_HOOKS, pause=bounded_pause(limit_s))
    roots = bench.Roots(bench.core_lock_dir())
    asked = None if count is None else bench.CoreCount(count)
    return bench.claimed(bench.Settings.from_environment(), asked, roots, hooks, bench_line.Turn.AT_ONCE)


def room_of_host() -> int:
    """Return the most reserved cores of one L3 group of the host, or 0 on a host that reserves none."""
    reserved = bench.read_reserved(bench.Settings.from_environment().slice_name)
    return max((len(group) for group in bench.cache_groups(bench.cores_of(reserved))), default=0)


@dataclass(frozen=True, slots=True)
class Host:
    """How a compare gets its cores (the cores).

    `claim` takes the count of the cores, or None for each reserved core, and the limit of the wait in seconds.  `room`
    gives the most cores of one L3 group, and `clock` the time in seconds.
    """

    claim: Callable[[int | None, float], ClaimOfHost] = claim_of_host
    room: Callable[[], int] = room_of_host
    clock: Callable[[], float] = time.monotonic


THIS_HOST = Host()


@contextlib.contextmanager
def booked_cores(changed: Sequence[str], title: str) -> Iterator[None]:
    """Book the reserved cores of the host for the block, when a change can change a program of the compare (the cores).

    The booking ends with the block, or when the compare of the landing ends it.  A host that reserves no core, or that
    gives no file of the booking, has none.

    Args:
        changed: The paths that the change touches
        title: The words that name the landing for a claim that waits
    """
    with contextlib.ExitStack() as stack:
        if any(path.startswith(PROGRAM_PREFIXES) for path in changed):
            try:
                if room_of_host():
                    stack.enter_context(bench_line.booked(bench.core_lock_dir(), title))
            except (bench.BenchError, OSError) as problem:
                check_report.write_line(f"{VOICE}: the landing books no reserved core: {problem}")
        yield


def measure(
    item: Bench, places: Mapping[str, Path], exceptions: Mapping[str, Exceptions], where: bench.Placement
) -> int:
    """Compare one bench with the ones of main on its cores, print its rows, and return the exit (the compare).

    `places` gives the directory of the programs of each side, BUILD and one or both of SETS, and `exceptions` the ones
    that count beside each main.  `where` holds the cores of the bench, a part of the claim of the compare.

    Raises:
        SpeedError: If a program of the build ends with an error or prints no reports
        KeptError: If a program of a main does so, or its runs do not compare with the ones of the build
    """
    bench.announce(where)
    rounds = bench.Rounds(where, span=len(places))

    def run_one(side: str, order: int) -> bench_record.RunRecord:
        """Run the program of one side with one order of its sections."""
        program = item.program(places[side], order)
        words = (str(program), *bench.host_profile_words(os.environ))
        return rounds.run(words, item.name, program, paths.REPO_ROOT, f"{side}, order {order}")

    mains = [side for side in SETS if side in places]
    return shown(item, compare(run_one, lambda row: exceptions[row.beside].limit_of(item.name, row), mains))


# ── The programs of main ───────────────────────────────────────────────────


@contextlib.contextmanager
def held_store(store: Path) -> Iterator[None]:
    """Hold the lock of the store for the block, which only copies files."""
    with open(store / STORE_LOCK, "a", encoding="ascii") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        yield


def facts_of(directory: Path, name: str) -> dict[str, Any] | None:
    """Return the facts of the kept programs of a bench in the directory of one main: its commit, its digest, the time of
    the landing and the lines of the exceptions that main had.  None when the directory has no such bench."""
    try:
        found: dict[str, Any] = json.loads((directory / f"{name}.json").read_text(encoding="utf-8"))
    except FileNotFoundError:
        return None
    return found


def take_programs(store: Path, into: Path) -> None:
    """Copy the programs of each main of the store into a directory, so a landing can replace them in the store."""
    with held_store(store):
        for name in SETS:
            if (store / name).is_dir():
                shutil.copytree(store / name, into / name)


def remove_programs(name: str, directory: Path) -> None:
    """Remove the programs of a bench and their facts from the directory of one main.  The caller holds the store."""
    (directory / f"{name}.json").unlink(missing_ok=True)
    for order in range(1, ORDERS + 1):
        (directory / f"{name}.{order}").unlink(missing_ok=True)


def write_programs(item: Bench, programs: Path, into: Path, facts: Mapping[str, object]) -> None:
    """Write the programs of a bench with their facts into the directory of one main.  The caller holds the store.

    The old ones go first and the facts come last, so an error in the middle leaves a bench that does not compare.
    """
    remove_programs(item.name, into)
    for order in range(1, ORDERS + 1):
        target = item.program(into, order)
        cache.write_atomic(target, item.program(programs, order).read_bytes())
        target.chmod(0o755)
    cache.write_atomic(into / f"{item.name}.json", json.dumps(facts, indent=1).encode("utf-8"))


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


def keep_programs(
    build: Path, root: Path, is_landed: Callable[[str], bool], commit: str, now: float | None = None
) -> str:
    """Keep the programs of a landed build as the ones of main, and return a line for a person or "" (the programs of
    main).

    A run with no compare, such as one of a change of a text, keeps nothing.  A build of other code than the
    landed one keeps nothing either: the search of a red batch can build one more commit after the accepted one.  The programs also
    replace the older main of their bench when that one is older than EARLIER_DAYS days, absent or not usable.
    Complexity: two copies of each program.

    Args:
        build: The build directory of the run
        root: The tree with the exceptions
        is_landed: Tells if a commit holds the code of the landed one
        commit: The commit that landed, which can hold the metrics too
        now: The time of the landing in seconds since the epoch, or None for the clock
    """
    time_s = time.time() if now is None else now
    directory, store = build / DIRECTORY, cache.cache_root(STORE)
    if store is None or not (directory / RESULT).is_file():
        return ""
    try:
        result: dict[str, Any] = json.loads((directory / RESULT).read_text(encoding="utf-8"))
        if not is_landed(result["head"]):
            return (
                f"{VOICE}: the build is of {result['head'][:10]} and not of the landed code, so main keeps its programs"
            )
        text = root.joinpath(EXCEPTIONS).read_text(encoding="utf-8")
        benches = read_benches(directory)
        left = []
        with held_store(store):
            for item in benches:
                digest = digest_of(item, directory)
                if result["passed"].get(item.name) != digest:
                    left.append(item.name)
                    continue
                facts = {
                    "commit": commit,
                    "digest": digest,
                    "time": time_s,
                    "exceptions": exception_lines(text),
                }
                write_programs(item, directory, store / MAIN, facts)
                older = facts_of(store / EARLIER, item.name)
                is_old = older is None or time_s - float(older["time"]) > EARLIER_DAYS * DAY_S
                if is_old or item.name in result["unusable"]:
                    write_programs(item, directory, store / EARLIER, facts)
            for path in (path for side in SETS for path in sorted((store / side).glob("*.json"))):
                if path.stem not in {item.name for item in benches}:
                    remove_programs(path.stem, path.parent)
    except (OSError, ValueError, KeyError, SpeedError) as problem:
        return f"{VOICE}: the programs of main are not kept, so the next compare reads the ones before: {problem!r}"
    if not left:
        return ""
    return f"{VOICE}: no compare measured {', '.join(left)}, so the next landing compares with the programs before"


# ── The command ────────────────────────────────────────────────────────────


def verdict_path(build: Path, kept: Path, item: Bench) -> Path | None:
    """Return the file of the kept verdict of a compare, or None when the caches are off (the kept verdict).

    The key holds the programs of each side, the lines of the exceptions, the lines that each main had, and this module.
    """
    store = cache.cache_root(VERDICTS)
    if store is None:
        return None
    mains = [facts_of(kept / side, item.name) for side in SETS]
    key = [
        item.name,
        digest_of(item, build / DIRECTORY),
        [[facts["digest"], facts["exceptions"]] if facts is not None else [] for facts in mains],
        exception_lines(paths.REPO_ROOT.joinpath(EXCEPTIONS).read_text(encoding="utf-8")),
        cells.loaded_digest(Path(__file__)),
    ]
    return store / hashlib.sha256(json.dumps(key).encode("utf-8")).hexdigest() / "verdict.json"


def stands(path: Path | None, item: Bench) -> tuple[int, str] | None:
    """Return the exit and the text of the kept verdict of a compare, or None when it has none (the kept verdict)."""
    if path is None or not path.is_file():
        return None
    verdict = json.loads(path.read_text(encoding="utf-8"))
    return int(verdict["exit"]), f"{VOICE}: {item.name}: the verdict of the same programs stands\n{verdict['text']}"


def own_lines(output: str) -> str:
    """Return the lines of this command in the output of a compare."""
    return "\n".join(line for line in output.splitlines() if line.startswith(VOICE))


def shown_output(status: int, output: str) -> str:
    """Return what a landing shows of a compare: the lines of this command, and the end of the output after an error.

    ctest cuts the end of a long output off, and there stand the refusals and the text of an error.  So the tables of
    the runs stay out.  The history of the benches holds each run.
    """
    if status in (ExitCode.OK, ExitCode.FINDINGS, ExitCode.SKIPPED):
        return own_lines(output)
    return "\n".join([own_lines(output), *output.splitlines()[-ERROR_LINES:]])


def keep_verdict(path: Path | None, done: proc.Completed) -> None:
    """Keep the verdict of a compare that passed or refused, with its lines of this command (the kept verdict)."""
    if path is None or done.exit not in (ExitCode.OK, ExitCode.FINDINGS):
        return
    cache.write_atomic(path, json.dumps({"exit": done.exit, "text": own_lines(done.out)}).encode("utf-8"))
    cache.hold_bound(path.parent.parent, cache.LIMITS[VERDICTS])


def run_turn(build: Path, kept: Path, parts: Mapping[Bench, Part]) -> dict[Bench, tuple[int, str]]:
    """Run the compares of one turn at the same time, each in a process of its own on its part of the claim, and return
    their exits and outputs.

    A pass and a refusal are kept (the kept verdict).  An error and a stop signal end each process of the turn first,
    so no program stays on a reserved core.

    Raises:
        proc.ToolFailed: If a compare cannot start, or it runs past its limit
    """
    results: dict[Bench, tuple[int, str]] = {}
    running: dict[Bench, proc.Running] = {}
    command = [sys.executable, str(paths.REPO_ROOT / "utils/bin/loop"), "speed", str(build), "--kept", str(kept)]
    try:
        for item, part in parts.items():
            words = [*command, "--program", item.name, "--within", part.text()]
            running[item] = proc.start(proc.Command(words, timeout_s=PROGRAM_LIMIT_S, stderr=proc.Output.MERGE))
        while running:
            for item, child in tuple(running.items()):
                done = child.poll(POLL_S)
                if done is not None:
                    del running[item]
                    keep_verdict(verdict_path(build, kept, item), done)
                    results[item] = done.exit, done.out
    finally:
        for child in running.values():
            child.stop()
    return results


@dataclass(frozen=True, slots=True)
class Part:
    """The cores of one bench of a turn, slot 0 first, and its setup core or None (the cores of a run of
    assay.loop.bench)."""

    order: tuple[int, ...]
    setup: int | None = None

    def text(self) -> str:
        """Return the part as a word of the command line, such as "224,226" or "224,226:238" with a setup core."""
        cores = ",".join(str(core) for core in self.order)
        return cores if self.setup is None else f"{cores}:{self.setup}"

    @classmethod
    def of_text(cls, text: str) -> Part:
        """Read a part from its word.

        Raises:
            ValueError: If the word holds something other than CPU numbers in the form of text()
        """
        cores, _, setup = text.partition(":")
        return cls(tuple(int(core) for core in cores.split(",")), int(setup) if setup else None)


def parts_of_turn(turn: Sequence[Bench], order: Sequence[int], groups: bench_groups.Groups) -> dict[Bench, Part]:
    """Return the part of the claim for each bench of a turn that finds enough cores (the cores).

    A core that no bench of the turn uses is the setup core of each of them.  With no such core, the last slot of a
    bench takes the role.
    """
    found = bench_groups.parts_of([item.cores for item in turn], order, groups)
    taken = {core for part in found if part is not None for core in part}
    idle = next((core for core in reversed(order) if core not in taken), None)
    return {
        item: Part(part, idle if idle is not None or len(part) == 1 else part[-1])
        for item, part in zip(turn, found, strict=True)
        if part is not None
    }


def run_benches(build: Path, kept: Path, benches: Sequence[Bench], host: Host) -> dict[Bench, tuple[int, str]]:
    """Run the compare of each bench in turns, and return their exits and outputs (the cores).

    One claim of each reserved core takes all the benches when no other claim holds a core.  Else the benches that fit
    in one L3 group run on the first group with no other claim, and then the larger ones wait for the whole host.  The
    two claims share the wait of WAIT_LIMIT_S.  A bench that finds no cores gets the exit SKIPPED and a line with the
    reason.

    Raises:
        proc.ToolFailed: If a compare cannot start, or it runs past its limit
    """
    results: dict[Bench, tuple[int, str]] = {}
    if not benches:
        return results
    left_s = WAIT_LIMIT_S

    def run_on(count: int | None, limit_s: float, some: Sequence[Bench]) -> None:
        """Run some benches in turns on one claim, and take its wait off the time that is left."""
        nonlocal left_s
        started = host.clock()
        with host.claim(count, limit_s) as where:
            left_s = max(0.0, left_s - (host.clock() - started))
            groups = bench.cache_groups(bench.cores_of(where.reserved))
            for turn in turns_of(some, len(where.order)):
                results.update(run_turn(build, kept, parts_of_turn(turn, where.order, groups)))

    reason = "the host has too few cores for it"
    try:
        try:
            run_on(None, 0.0, benches)
        except CoresHeld:
            room = host.room()
            small = [item for item in benches if item.cores <= room]
            large = [item for item in benches if item.cores > room]
            check_report.write_line(
                f"{VOICE}: another claim holds reserved cores, so each bench of at most {room} cores runs in the first "
                "free L3 group, and a larger one waits for the whole host"
            )
            if small:
                run_on(max(item.cores for item in small), left_s, small)
            if large:
                run_on(None, left_s, large)
    except (CoresHeld, bench.BenchError) as problem:
        reason = f"the host gives no cores: {problem}"
    for item in benches:
        results.setdefault(item, (ExitCode.SKIPPED, f"{VOICE}: {item.name}: not measured, because {reason}"))
    return results


def turns_of(benches: Sequence[Bench], room: int) -> list[list[Bench]]:
    """Return the benches in turns, so that the benches of one turn fit on `room` cores together.

    So a bench waits only for the benches of others.  A bench that is larger than the room gets a turn of its own.
    Complexity: O(n * t) for n benches and t turns.
    """
    turns: list[list[Bench]] = []
    for item in benches:
        fitting = (turn for turn in turns if sum(other.cores for other in turn) + item.cores <= room)
        turn = next(fitting, None)
        if turn is None:
            turns.append([item])
        else:
            turn.append(item)
    return turns


def compare_build(build: Path, store: Path, is_fresh: bool = False, host: Host = THIS_HOST) -> int:
    """Compare each bench of a build with the ones of main, and return the exit (the compare).

    A pass and a refusal of the same programs stand with no run, except with `is_fresh` (the kept verdict).  The others
    run on the claims of run_benches().  The result of the build names its commit,
    the digest of each bench that passed, and each bench whose kept programs are not usable any more, which a landing
    replaces.  A bench that main does not have passes with no run.

    Raises:
        SpeedError: If an input of the build does not read
    """
    directory = build / DIRECTORY
    forget_result(build)
    benches = read_benches(directory)
    passed: dict[str, str] = {}
    unusable: list[str] = []
    states: list[int] = []
    with tempfile.TemporaryDirectory(prefix="speed-", dir=cache.work_root()) as scratch:
        kept = Path(scratch)
        take_programs(store, kept)
        changed = []
        for item in benches:
            passed[item.name] = digest = digest_of(item, directory)
            facts = facts_of(kept / MAIN, item.name)
            if facts is None:
                states.append(ExitCode.SKIPPED)
                check_report.write_line(
                    f"{VOICE}: {item.name}: this host keeps no program of main, so nothing compares"
                )
            elif facts["digest"] == digest:
                check_report.write_line(f"{VOICE}: {item.name}: the same code as main")
            else:
                changed.append(item)
        gone = sorted({path.stem for path in (kept / MAIN).glob("*.json")} - {item.name for item in benches})
        if gone:
            check_report.write_line(f"{VOICE}: main has these benches, and the build does not: {', '.join(gone)}")
        results: dict[Bench, tuple[int, str]] = {}
        for item in changed if not is_fresh else ():
            earlier = stands(verdict_path(build, kept, item), item)
            if earlier is not None:
                results[item] = earlier
        results.update(run_benches(build, kept, [item for item in changed if item not in results], host))
        for item in changed:
            status, output = results[item]
            check_report.write_line(shown_output(status, output))
            if status == ExitCode.MISSING_INPUT:
                unusable.append(item.name)
            elif status != ExitCode.OK:
                del passed[item.name]
            states.append(ExitCode.SKIPPED if status == ExitCode.MISSING_INPUT else status)
    result = {
        "head": bench.head_of(paths.REPO_ROOT),
        "passed": passed,
        "unusable": unusable,
    }
    cache.write_atomic(directory / RESULT, json.dumps(result, indent=1).encode("utf-8"))
    if any(status not in (ExitCode.OK, ExitCode.SKIPPED) for status in states):
        return ExitCode.FINDINGS
    return ExitCode.SKIPPED if ExitCode.SKIPPED in states else ExitCode.OK


def compare_one(build: Path, kept: Path, name: str, part: Part) -> int:
    """Compare one bench of a build with the programs of each main in a directory, on its part of the claim of the
    compare, and return the exit.

    The exit is SKIPPED when the host gives no cores, and MISSING_INPUT when the programs of a main are not usable any
    more, such as after a change of the harness or of the directory of the compiler.

    Raises:
        SpeedError: If the build has no such bench, or a program of the build ends with an error
    """
    item = next((item for item in read_benches(build / DIRECTORY) if item.name == name), None)
    if item is None:
        raise SpeedError(f"the build has no bench {name}")
    text = paths.REPO_ROOT.joinpath(EXCEPTIONS).read_text(encoding="utf-8")
    places, exceptions = {BUILD: build / DIRECTORY}, {}
    digests: set[str] = set()
    for side in SETS:
        facts = facts_of(kept / side, name)
        if facts is None or facts["digest"] in digests:
            continue
        digests.add(facts["digest"])
        places[side], exceptions[side] = (
            kept / side,
            read_exceptions(text, facts["exceptions"]),
        )
        check_report.write_line(f"{VOICE}: {name}: compare with {side} {str(facts['commit'])[:10]}")
    try:
        where = bench.part_of_claim(part.order, part.setup, bench.Settings.from_environment())
        return measure(item, places, exceptions, where)
    except bench.BenchError as problem:
        check_report.write_line(f"{VOICE}: {name}: not measured, because the host gives no cores: {problem}")
        return ExitCode.SKIPPED
    except KeptError as problem:
        check_report.write_line(f"{VOICE}: {name}: not measured, and a landing replaces the kept programs: {problem}")
        return ExitCode.MISSING_INPUT


def main(argv: list[str]) -> int:
    """Compare the benches of a build with the ones of main (the docstring of the module gives the exits).

    A stop signal ends the programs first, and the exit is then 130 (stopped_in_order() of assay.loop.bench).
    """
    return bench.stopped_in_order(lambda: run_command(argv))


def run_command(argv: list[str]) -> int:
    """Run the command with its words, and return its exit."""
    parser = cli.parser(
        VOICE,
        "compare the benches of a build with the ones of main, and refuse a slower row",
    )
    parser.add_argument(
        "build_dir",
        metavar="BUILD_DIR",
        type=Path,
        help="a build of the preset release-v3",
    )
    parser.add_argument(
        "--landing",
        dest="is_landing",
        action="store_true",
        help="run only in a landing",
    )
    parser.add_argument("--fresh", dest="is_fresh", action="store_true", help="read no kept verdict")
    parser.add_argument("--program", metavar="NAME", default="", help="compare only this bench")
    parser.add_argument(
        "--kept",
        type=Path,
        metavar="DIR",
        help="a copy of the kept programs; only with --program",
    )
    parser.add_argument(
        "--within",
        type=Part.of_text,
        metavar="CORES",
        help="the cores of the bench out of the claim of the caller, such as 224,226 or 224,226:238 with a setup core; "
        "only with --program",
    )
    options = parser.parse_args(argv)
    build: Path = options.build_dir.resolve()
    if options.is_landing and not os.environ.get(LANDING_VARIABLE):
        check_report.write_line(f"{VOICE}: this test runs only in a landing.  By hand: loop speed {build}")
        return ExitCode.SKIPPED
    if not bool(options.program) == (options.kept is not None) == (options.within is not None):
        parser.error("give --program, --kept and --within together")
    try:
        if options.program:
            return compare_one(build, options.kept, options.program, options.within)
        store = cache.cache_root(STORE)
        if store is None:
            check_report.write_line(f"{VOICE}: the caches are off, so no programs of main are kept")
            return ExitCode.SKIPPED
        try:
            return compare_build(build, store, options.is_fresh)
        finally:
            if options.is_landing:
                bench_line.end_bookings(bench.core_lock_dir())
    except (
        SpeedError,
        bench.BenchError,
        bench_record.RecordError,
        proc.ToolFailed,
        OSError,
        ValueError,
    ) as problem:
        check_report.write_line(f"{VOICE}: {problem}", is_error=True)
        return ExitCode.FINDINGS

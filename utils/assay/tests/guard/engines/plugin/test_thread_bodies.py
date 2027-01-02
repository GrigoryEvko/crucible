"""The test of the doors that run two bodies at the same time: the compile must refuse each race of the table.

usage: guard selftest tests.guard.engines.plugin.test_thread_bodies [--all | --runs] [--jobs N] [--plugin PATH]
           --build-dir DIR

With no option, the test judges the fixed share of the table (share_of_cases of programs/thread_bodies.py), and with
--all each combination of its rows.  The frame (programs/frame.py) tells which answers fail.  The report counts the
programs of each known gap, and the test fails when a count is not the one of its row in GAPS.

With --runs, the test compares the model with ThreadSanitizer: each pair of bodies runs one time on two threads, with no
door of the base.  The build is one with ThreadSanitizer then.

A build with no such sanitizer or with no plugin gives SKIPPED.  The ctest test plugin_thread_bodies judges the share.
The steps thread-bodies and thread-races of the plan of `loop nightly` (assay.loop.plan) judge the whole table and run
each pair.
"""

import argparse
import functools
from collections.abc import Callable
from pathlib import Path

from assay.core import report as check_report
from assay.core.exit import ExitCode
from assay.tests.guard.engines.plugin.programs import frame, thread_bodies

VOICE = "thread bodies"
# The headers of the doors take most of the time of a compile, so the share stands in one file.
PROGRAMS_OF_FILE = 200
RUNS_OF_FILE = 200
JOBS = 8


def file_of_table(first: int) -> frame.Batch:
    """Return the file of the whole table that starts with the program number `first`."""
    return thread_bodies.batch_of(f"table from {first}", thread_bodies.all_cases(first, first + PROGRAMS_OF_FILE))


def file_of_runs(first: int) -> frame.Batch:
    """Return the file of the runs that starts with the pair number `first`."""
    return thread_bodies.run_of(f"runs from {first}", thread_bodies.runs_of_table(first, first + RUNS_OF_FILE))


def file_of_share() -> frame.Batch:
    """Return the file of the share."""
    return thread_bodies.batch_of("share", thread_bodies.share_of_cases())


def count_gaps(report: frame.Report, is_whole: bool) -> int:
    """Write the count of each known gap, and return FINDINGS when one is not the count of its row."""
    status = ExitCode.OK
    for gap in thread_bodies.GAPS:
        expected = gap.in_table if is_whole else gap.in_share
        found = report.gaps[gap.name]
        check_report.write_line(f"{VOICE}: {found} programs of the known gap: {gap.name}")
        if found != expected:
            check_report.write_line(f"{VOICE}: the row of this gap in GAPS tells {expected}", is_error=True)
            status = ExitCode.FINDINGS
    return status


def main(argv: list[str]) -> int:
    """Judge the share or the whole table, or run each pair of bodies, and print each failure."""
    parser = argparse.ArgumentParser(prog="test_thread_bodies", description="two bodies at the same time, and a race")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--all", action="store_true", dest="is_whole", help="judge the whole table")
    mode.add_argument("--runs", action="store_true", dest="is_run", help="compare the model with ThreadSanitizer")
    parser.add_argument("--jobs", type=int, default=JOBS, help="the number of files at the same time")
    parser.add_argument("--plugin", type=Path, default=None, help="a plugin in place of the one of the build")
    parser.add_argument("--build-dir", type=Path, required=True, metavar="DIR", help="a build with the sanitizer")
    options = parser.parse_args(argv)
    makers: list[Callable[[], frame.Batch]] = [file_of_share]
    if options.is_whole:
        starts = range(0, thread_bodies.count_of_cases(), PROGRAMS_OF_FILE)
        makers = [functools.partial(file_of_table, first) for first in starts]
    elif options.is_run:
        starts = range(0, sum(1 for _ in thread_bodies.runs_of_table()), RUNS_OF_FILE)
        makers = [functools.partial(file_of_runs, first) for first in starts]
    status, report = frame.judge(
        VOICE,
        options.build_dir.resolve(),
        options.plugin,
        options.jobs,
        makers,
        None if options.is_run else thread_bodies.smaller_forms,
        frame.THREAD if options.is_run else frame.ADDRESS,
    )
    if status == ExitCode.SKIPPED:
        return status
    if not options.is_run:
        status = max(status, count_gaps(report, options.is_whole))
    counts = report.counts
    check_report.write_line(
        f"{VOICE}: {counts['programs']} programs in {len(makers)} files, {counts['stale']} of them with a race, "
        f"{counts['right and refused']} right and refused, {report.count_of_failures()} failures"
    )
    return status

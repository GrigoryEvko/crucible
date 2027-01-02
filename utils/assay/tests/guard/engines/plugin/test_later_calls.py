"""The test of the rule view-escape on the table of the later calls: the plugin must give the answer of the model and of
the run.

usage: guard selftest tests.guard.engines.plugin.test_later_calls [--all] [--jobs N] [--plugin PATH] --build-dir DIR

With no --all, the test judges the fixed share of the table (share_of_cases of programs/later_calls.py), and with --all
each combination of its rows.  The frame (programs/frame.py) tells which answers fail.  The report counts the programs
of each known gap, and the test fails when a count is not the one of its row in GAPS.

A build with no AddressSanitizer or with no plugin gives SKIPPED.  The ctest test plugin_later_calls judges the share,
and the step later-calls of the plan of `loop nightly` (assay.loop.plan) judges the whole table.
"""

import argparse
import functools
from collections.abc import Callable
from pathlib import Path

from assay.core import report as check_report
from assay.core.exit import ExitCode
from assay.tests.guard.engines.plugin.programs import frame, later_calls

VOICE = "later calls"
PROGRAMS_OF_FILE = 150
# The share stands in files of one length, so that they end at about the same time.
FILES_OF_SHARE = 3
JOBS = 8


def file_of_table(first: int) -> frame.Batch:
    """Return the file of the whole table that starts with the program number `first`."""
    return later_calls.batch_of(f"table from {first}", later_calls.all_cases(first, first + PROGRAMS_OF_FILE))


def files_of_share() -> list[Callable[[], frame.Batch]]:
    """Return the makers of the files of the share."""
    cases = later_calls.share_of_cases()
    return [
        functools.partial(later_calls.batch_of, f"share {part}", cases[part::FILES_OF_SHARE])
        for part in range(FILES_OF_SHARE)
    ]


def main(argv: list[str]) -> int:
    """Judge the share or the whole table, and print each failure."""
    parser = argparse.ArgumentParser(prog="test_later_calls", description="later calls against the rule view-escape")
    parser.add_argument("--all", action="store_true", dest="is_whole", help="judge the whole table")
    parser.add_argument("--jobs", type=int, default=JOBS, help="the number of files at the same time")
    parser.add_argument("--plugin", type=Path, default=None, help="a plugin in place of the one of the build")
    parser.add_argument("--build-dir", type=Path, required=True, metavar="DIR", help="a build with AddressSanitizer")
    options = parser.parse_args(argv)
    makers = files_of_share()
    if options.is_whole:
        starts = range(0, later_calls.count_of_cases(), PROGRAMS_OF_FILE)
        makers = [functools.partial(file_of_table, first) for first in starts]
    status, report = frame.judge(
        VOICE, options.build_dir.resolve(), options.plugin, options.jobs, makers, later_calls.smaller_forms
    )
    if status == ExitCode.SKIPPED:
        return status
    for gap in later_calls.GAPS:
        expected = gap.in_table if options.is_whole else gap.in_share
        found = report.gaps[gap.name]
        check_report.write_line(f"{VOICE}: {found} programs of the known gap: {gap.name}")
        if found != expected:
            check_report.write_line(f"{VOICE}: the row of this gap in GAPS tells {expected}", is_error=True)
            status = ExitCode.FINDINGS
    counts = report.counts
    check_report.write_line(
        f"{VOICE}: {counts['programs']} programs in {len(makers)} files, {counts['stale']} of them stale, "
        f"{counts['right and refused']} right and refused, {report.count_of_failures()} failures"
    )
    return status

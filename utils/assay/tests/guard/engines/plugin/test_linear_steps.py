"""The test of the rule must-consume on random programs with linear values.

usage: guard selftest tests.guard.engines.plugin.test_linear_steps [--files N] [--jobs N] [--plugin PATH] --build-dir DIR

With no --files, the test judges one file with programs of each family and of each kind of a fault (file_of_share of
programs/linear_steps.py), and no program runs.  With --files, it judges N files of each family, and the programs of a
family with an oracle run too.  The frame (programs/frame.py) tells which answers fail.  The report counts the programs
of the known gap.

A build with no AddressSanitizer or with no plugin gives SKIPPED.  The ctest test plugin_linear_steps judges the one
file, and the step linear-steps of the plan of `loop nightly` (assay.loop.plan) judges many files.
"""

import argparse
import functools
from collections.abc import Callable
from pathlib import Path

from assay.core import report as check_report
from assay.core.exit import ExitCode
from assay.tests.guard.engines.plugin.programs import frame, linear_steps

VOICE = "linear steps"
# The programs of each family in the file of the gate: the ones with no fault, and the ones with each kind of a fault.
RIGHT_PROGRAMS = 10
PROGRAMS_OF_FAULT = 2
PROGRAMS_OF_FILE = 200
JOBS = 8


def main(argv: list[str]) -> int:
    """Judge the share or some files of each family, and print each failure."""
    parser = argparse.ArgumentParser(prog="test_linear_steps", description="linear values and the rule must-consume")
    parser.add_argument("--files", type=int, default=0, help="the number of files of each family")
    parser.add_argument("--jobs", type=int, default=JOBS, help="the number of files at the same time")
    parser.add_argument("--plugin", type=Path, default=None, help="a plugin in place of the one of the build")
    parser.add_argument("--build-dir", type=Path, required=True, metavar="DIR", help="a build with AddressSanitizer")
    options = parser.parse_args(argv)
    makers: list[Callable[[], frame.Batch]] = [
        functools.partial(linear_steps.file_of_share, RIGHT_PROGRAMS, PROGRAMS_OF_FAULT)
    ]
    if options.files:
        makers = [
            functools.partial(linear_steps.file_of, seed, family, PROGRAMS_OF_FILE)
            for seed in range(options.files)
            for family in linear_steps.FAMILIES
        ]
    status, report = frame.judge(
        VOICE, options.build_dir.resolve(), options.plugin, options.jobs, makers, linear_steps.smaller_forms
    )
    if status == ExitCode.SKIPPED:
        return status
    for name, count in report.gaps.items():
        check_report.write_line(f"{VOICE}: {count} programs of the known gap: {name}")
    counts = report.counts
    check_report.write_line(
        f"{VOICE}: {counts['programs']} programs in {len(makers)} files, {counts['stale']} of them with a fault, "
        f"{counts['right and refused']} right and refused, {report.count_of_failures()} failures"
    )
    return status

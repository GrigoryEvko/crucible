"""The run of the named cases of a test of the adapter.

A test with many cases takes the names of some cases as its arguments, so a
person can run one of them alone.  A name that is no case is an error: else a
wrong name runs nothing, and the test says that each of its 0 cases passed.

With no name, each case runs in a child interpreter of its own, which starts
the test with the name of that case.  The children run at the same time
(child_runner), and no case meets the plans, the patches or the counts that
another case leaves in the process.

With the words `--part K/N`, the cases of one part of N run in this way
(child_runner.positions_of).  test/CMakeLists.txt runs a long test as N tests.
"""

from __future__ import annotations

import gc
import os
from collections.abc import Callable, Mapping, Sequence
from typing import Any

from child_runner import CHILD_SECONDS, VESSEL_DIRECTORY, positions_of, run_children

# The most questions of wait_for_regions, which take some seconds on an idle host.
MOST_WAITS = 1 << 18


def run_cases(test: str, cases: Mapping[str, Callable[[], list[str]]], names: Sequence[str],
              errors: tuple[type[Exception], ...] = ()) -> int:
    """Run the named cases of a test here, or each case in a child for no name, and print each problem one time.

    The garbage collection after each case ends the models of the case, so no
    case meets the plans of the one before it.

    Args:
        test: The name of the test, which is the name of its file with no
            suffix
        cases: Each case, which gives one line for each problem
        names: The names of the cases to run, none for each case, or the two words of a part
        errors: The classes of the errors that are a problem of a case.  An
            error of another class ends the test

    Returns:
        0 when no case has a problem and each name is a case, else 1
    """
    if not names or names[0] == "--part":
        listed = list(cases)
        return run_in_children(test, [listed[position] for position in positions_of(len(listed), names)])
    unknown = sorted(set(names) - cases.keys())
    if unknown:
        print(f"  FAIL: no case has the name {unknown}, and the cases are {list(cases)}", flush=True)
        return 1
    chosen = [name for name in cases if name in names]
    has_problem = False
    for name in chosen:
        try:
            problems = cases[name]()
        except errors as error:
            problems = [f"raises {type(error).__name__}: {error}"]
        for problem in dict.fromkeys(problems):
            has_problem = True
            print(f"  FAIL: {name}: {problem}", flush=True)
        gc.collect()
    if not has_problem:
        print(passed_line(test, len(chosen)), flush=True)
    return int(has_problem)


def wait_for_regions(ctx: Any, count: int) -> int:
    """Wait until the background thread of a session gave a count of its models and forms their regions.

    A flush covers the ops of a forward.  The background thread takes the exit of the forward after them, so the region can
    come after the flush (note_exit of crucible/BackgroundThread.h).  A test that counts replays waits here in place of one
    more call on a slow host.

    Args:
        ctx: The session (CrucibleNative), between two forwards
        count: The count of the regions

    Returns:
        The count of the regions at the end, which is less after MOST_WAITS questions
    """
    found = 0
    for _ in range(MOST_WAITS):
        ctx.flush()
        found = sum(region != 0 for region in regions_of(ctx))
        if found >= count:
            break
        os.sched_yield()
    return found


def regions_of(ctx: Any) -> list[int]:
    """The region of each model and of each form of a session, in the order of their start, with 0 for none."""
    module = ctx._dispatch.replay_module()
    return [module.region_of(ctx._handle, entry.number) for entry in ctx._live_forwards() if entry.number is not None]


def wait_for_other_region(ctx: Any, known: int = 0) -> int:
    """Wait until the last model or form of a session has a region, and another one than a known region (wait_for_regions).

    Returns:
        The region at the end, which is 0 or the known one after MOST_WAITS questions
    """
    found = known
    for _ in range(MOST_WAITS):
        ctx.flush()
        found = regions_of(ctx)[-1]
        if found not in (0, known):
            break
        os.sched_yield()
    return found


def passed_line(test: str, count: int) -> str:
    """Give the last line of a run of a test in which each of its COUNT cases passed."""
    return f"{test}: each of the {count} cases passed"


def run_in_children(test: str, names: Sequence[str]) -> int:
    """Run each named case of a test in a child, print the output of each child with a problem, and give the exit code.

    A child passes only with the exit code 0 and the last line of a run of one
    case, so a child that ends before its case fails the test.
    """
    children = run_children([str(VESSEL_DIRECTORY / f"{test}.py"), name] for name in names)
    has_problem = not names
    for name, child in zip(names, children, strict=True):
        if child is None:
            has_problem = True
            print(f"  FAIL: {name}: the child did not end in {CHILD_SECONDS} s", flush=True)
        elif child.returncode != 0 or passed_line(test, 1) not in child.stdout.splitlines():
            has_problem = True
            print(f"  FAIL: {name}: the child ends with {child.returncode}\n{child.stdout}{child.stderr[-2000:]}",
                  flush=True)
    if not has_problem:
        print(passed_line(test, len(names)), flush=True)
    return int(has_problem)

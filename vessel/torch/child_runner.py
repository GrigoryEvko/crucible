"""The run of the child interpreters of a test of the adapter.

A test whose cases can end the process, or whose cases change the state of
PyTorch, runs each case in a child interpreter of its own.  The children need
nothing from each other, and each one starts PyTorch, which takes seconds.  So
the runner starts CHILDREN_AT_ONCE of them at one time.
"""

from __future__ import annotations

import os
import subprocess
import sys
from collections.abc import Iterable, Sequence
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

# The directory that each child puts on its import path.  A child gets it as
# its first argument, because it starts from a text and not from a file.
VESSEL_DIRECTORY = Path(__file__).resolve().parent

# The most seconds of a child.
CHILD_SECONDS = 600

# The children that run at one time, each with one thread for its ops.  Each
# test of this runner has this count as its PROCESSORS in test/CMakeLists.txt.
CHILDREN_AT_ONCE = 16


def words_of_code(code: str) -> list[str]:
    """Give the arguments of an interpreter that runs CODE with the vessel directory as its first argument."""
    return ["-c", code, str(VESSEL_DIRECTORY)]


def run_child(words: Sequence[str]) -> subprocess.CompletedProcess[str] | None:
    """Run a child interpreter with the arguments WORDS, and give its result, or None after a timeout."""
    try:
        return subprocess.run([sys.executable, "-E", "-B", *words], env=dict(os.environ), capture_output=True,
                              text=True, timeout=CHILD_SECONDS, check=False)
    except subprocess.TimeoutExpired:
        return None


def run_children(commands: Iterable[Sequence[str]]) -> list[subprocess.CompletedProcess[str] | None]:
    """Run a child for the arguments of each command, and give the results in the order of the commands (run_child)."""
    with ThreadPoolExecutor(CHILDREN_AT_ONCE) as runners:
        return list(runners.map(run_child, commands))


def problems_of_child(name: str, child: subprocess.CompletedProcess[str] | None, markers: Sequence[str]) -> list[str]:
    """Give the problems of the child of the case NAME: a timeout, an exit that is not 0, and each marker it did not print."""
    if child is None:
        return [f"{name}: the child did not end in {CHILD_SECONDS} s"]
    problems: list[str] = []
    if child.returncode != 0:
        problems.append(f"{name}: the child ends with {child.returncode}: {child.stderr[-2000:]!r}")
    problems += [f"{name}: the child does not print {marker!r}: {child.stdout!r}" for marker in markers
                 if marker not in child.stdout]
    return problems


def judge_children(test: str, cases: Iterable[tuple[str, str, Sequence[str]]]) -> int:
    """Run the child of each case, print each problem in the order of the cases, and give the exit code of the test.

    Args:
        test: The name of the test, for its last line
        cases: The name, the code and the markers of each case

    Returns:
        0 when no child has a problem, else 1
    """
    listed = list(cases)
    children = run_children(words_of_code(code) for _, code, _ in listed)
    problems = [line for (name, _, markers), child in zip(listed, children, strict=True)
                for line in problems_of_child(name, child, markers)]
    for line in problems:
        print(f"  FAIL: {line}")
    if problems:
        return 1
    print(f"{test}: each check passed")
    return 0

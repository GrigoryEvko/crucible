"""The run of the child interpreters of a test of the adapter.

A test whose cases can end the process, or whose cases change the state of
PyTorch, runs each case in a child interpreter of its own.  The children need
nothing from each other, so CHILDREN_AT_ONCE of them run at one time.

The import of PyTorch takes 1.4 s of one CPU, and a test has up to 130 cases.
So one server imports it one time and forks each child (child_server.py).  On
2026-12-27, with the heap that the gate gives these tests, the 130 cases of
test_region_follow took 15.3 s and 224 s of CPU time with an import in each
child, and 5.8 s and 70 s of CPU time with the server.
"""

from __future__ import annotations

import json
import os
import subprocess
import sys
from collections.abc import Iterable, Mapping, Sequence
from pathlib import Path
from types import MappingProxyType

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


def run_children(commands: Iterable[Sequence[str]], seconds: Mapping[int, float] = MappingProxyType({}),
                 ) -> list[subprocess.CompletedProcess[str] | None]:
    """Run a child for the arguments of each command, and give the results in the order of the commands.

    Args:
        commands: The arguments of each interpreter: `-c` with a code, or the path of a script, and more words
        seconds: The most seconds of single children, by their positions.  Each other child has CHILD_SECONDS

    Returns:
        The exit code and the two texts of each child, or None for a child that did not end in time

    Raises:
        RuntimeError: If the server of the children fails
    """
    listed = [list(words) for words in commands]
    limits = [seconds.get(position, CHILD_SECONDS) for position in range(len(listed))]
    # With one thread for OpenBLAS, the import of PyTorch starts no thread, and the server can fork.
    server = subprocess.run([sys.executable, "-E", "-B", str(VESSEL_DIRECTORY / "child_server.py")],
                            input=json.dumps({"commands": listed, "seconds": limits}), capture_output=True, text=True,
                            env={**os.environ, "OPENBLAS_NUM_THREADS": "1"}, check=False)
    if server.returncode != 0:
        raise RuntimeError(f"the server of the children ends with {server.returncode}: {server.stderr[-2000:]}")
    results: list[tuple[int, str, str] | None] = json.loads(server.stdout)
    return [None if result is None else subprocess.CompletedProcess(words, *result)
            for words, result in zip(listed, results, strict=True)]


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


def positions_of(count: int, words: Sequence[str]) -> range:
    """Give the positions of the cases that the words of a command line select among COUNT cases.

    With no word, they are all positions.  With `--part K/N`, they are the positions whose remainder modulo N is K, so
    each case is in one part, and test/CMakeLists.txt runs each part as a test.

    Raises:
        SystemExit: If the words are no part, or if a part has no case
    """
    if not words:
        return range(count)
    index, _, parts = words[-1].partition("/")
    is_part = len(words) == 2 and words[0] == "--part" and index.isdecimal() and parts.isdecimal()
    if not is_part or not int(index) < int(parts) <= count:
        sys.exit(f"the words are {list(words)}, and the test takes --part K/N with 0 <= K < N <= {count}")
    return range(int(index), count, int(parts))


def judge_children(test: str, cases: Iterable[tuple[str, str, Sequence[str]]], words: Sequence[str] = ()) -> int:
    """Run the child of each case, print each problem in the order of the cases, and give the exit code of the test.

    Args:
        test: The name of the test, for its last line
        cases: The name, the code and the markers of each case
        words: The words of the command line, which can select a part of the cases (positions_of)

    Returns:
        0 when no child has a problem, else 1
    """
    known = list(cases)
    listed = [known[position] for position in positions_of(len(known), words)]
    children = run_children(words_of_code(code) for _, code, _ in listed)
    problems = [line for (name, _, markers), child in zip(listed, children, strict=True)
                for line in problems_of_child(name, child, markers)]
    for line in problems:
        print(f"  FAIL: {line}")
    if problems:
        return 1
    print(f"{test}: each check passed" if len(listed) == len(known) else
          f"{test}: each check of the {len(listed)} cases of the part {words[-1]} passed")
    return 0

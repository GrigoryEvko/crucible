"""Check that a link with the two bodies of the allocation door fails.

usage: check_heap_door_link.py BUILD_DIR NINJA

Claim
    src/foundation/os/Heap.cpp holds two arms of the allocation door, and a
    program holds one of them (cmake/HeapDoor.cmake).  Each link of the
    library foundation names a symbol of its own arm as a need, so a link that
    also holds the library foundation_on_hearth defines each function of the
    door two times.  Without that need, the linker takes the first body that
    it finds and gives no error.

Links
    Ninja gives the link command of each program.  The check takes the guard,
    the option --require-defined with the symbol of the arm, from the link of
    a program of foundation.  Then it runs the link of a program of
    foundation_on_hearth two times into a temporary directory:
      control  the command as it is.  It must succeed, so the check does not
               pass on a command that cannot link
      claim    the same command with the archive of foundation and the guard.
               It must fail with a duplicate of a function of the door

Verdict
    Exit 0 when the claim holds, 1 when it does not, and 2 on a usage error.
    Complexity: two links.
"""

from __future__ import annotations

import argparse
import re
import shlex
import subprocess
import sys
import tempfile
from collections.abc import Sequence
from pathlib import Path

GUARDED_PROGRAM = "test/foundation/test_core_heap"
HEARTH_PROGRAM = "test/foundation/test_heap_door_on_hearth"
HEARTH_ARCHIVE = "test/foundation/libfoundation_on_hearth.a"
ARCHIVE = "libfoundation.a"
GUARD = re.compile(r"^-Wl,--require-defined=\S*heap_door_of_the_c_library_\S*$")
# A function of the door that each of the two bodies defines.
DOOR_FUNCTION = "heap_take_words_"
DUPLICATE = re.compile(r"duplicate symbol|multiple definition", re.IGNORECASE)


class CheckError(Exception):
    """A link command that the check cannot read."""


def link_words(build: Path, ninja: str, program: str) -> list[str]:
    """Give the words of the link command of a program, from the driver on.

    Raises:
        CheckError: If Ninja gives no link command for the program
    """
    done = subprocess.run(
        [ninja, "-C", str(build), "-t", "commands", "-s", program], capture_output=True, text=True, check=False
    )
    for line in reversed(done.stdout.splitlines()):
        for part in line.split(" && "):
            words = shlex.split(part)
            if "-o" not in words or words[words.index("-o") + 1] != program:
                continue
            driver = next((at for at, word in enumerate(words) if re.search(r"g\+\+[^/]*$", word)), None)
            if driver is not None:
                return words[driver:]
    raise CheckError(f"ninja gives no link command for {program}: {done.stderr.strip()[:300]}")


def link_into(build: Path, words: Sequence[str], directory: Path) -> subprocess.CompletedProcess[str]:
    """Run a link command with its output, its map and its list of inputs in the directory."""
    changed = [word for word in words if not word.startswith(("-Wl,-Map=", "-Wl,--dependency-file="))]
    changed[changed.index("-o") + 1] = str(directory / "program")
    return subprocess.run(changed, cwd=build, capture_output=True, text=True, check=False)


def check_guard(build: Path, ninja: str) -> list[str]:
    """Give a line for each part of the claim that does not hold."""
    guards = [word for word in link_words(build, ninja, GUARDED_PROGRAM) if GUARD.match(word)]
    if len(guards) != 1:
        return [f"the link of {GUARDED_PROGRAM} names the symbol of its arm {len(guards)} times, not one time"]
    words = link_words(build, ninja, HEARTH_PROGRAM)
    if HEARTH_ARCHIVE not in words or ARCHIVE in words or any(GUARD.match(word) for word in words):
        return [f"the link of {HEARTH_PROGRAM} does not hold the archive {HEARTH_ARCHIVE} alone"]
    with tempfile.TemporaryDirectory(prefix="heap-door-link-") as name:
        directory = Path(name)
        control = link_into(build, words, directory)
        if control.returncode != 0:
            return [f"the control link of {HEARTH_PROGRAM} failed: {control.stderr.strip()[:600]}"]
        both = link_into(build, [*words, ARCHIVE, guards[0]], directory)
    if both.returncode == 0:
        return ["a link with the two bodies of the allocation door succeeded"]
    if not any(DUPLICATE.search(line) and DOOR_FUNCTION in line for line in both.stderr.splitlines()):
        return [f"the link with the two bodies failed for another reason: {both.stderr.strip()[:600]}"]
    return []


def main(arguments: Sequence[str]) -> int:
    """Run the two links of a build, and print the verdict."""
    parser = argparse.ArgumentParser(prog="check_heap_door_link.py")
    parser.add_argument("build", type=Path)
    parser.add_argument("ninja")
    try:
        options = parser.parse_args(arguments)
    except SystemExit:
        return 2
    try:
        problems = check_guard(options.build.resolve(), options.ninja)
    except CheckError as error:
        problems = [str(error)]
    for problem in problems:
        print(f"check_heap_door_link: {problem}")
    if problems:
        return 1
    print("check_heap_door_link: a link with the two bodies of the allocation door fails with a duplicate symbol.")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

"""Check that a link with the two bodies of the allocation door fails.

usage: check_heap_door_link.py BUILD_DIR NINJA OTHER_ARM

Claim
    src/foundation/os/Heap.cpp holds two arms of the allocation door, and a
    program holds one of them (cmake/HeapDoor.cmake).  Each link of the
    library foundation names the sign of the arm of the build as a need, so a
    link that also holds a body of the other arm defines each function of the
    door two times.  Without that need, the linker takes the first body that
    it finds and gives no error.

Links
    OTHER_ARM is the object of Heap.cpp with the arm that foundation does not
    take.  Ninja gives the link command of a program of foundation.  The check
    runs it three times into a temporary directory:
      control  the command as it is.  It must succeed, so the check does not
               pass on a command that cannot link
      plant    the command with OTHER_ARM before the libraries, and with no
               sign.  It must succeed, so it is the sign that refuses the two
               bodies
      claim    the command with OTHER_ARM at the same place.  It must fail
               with a duplicate of a function of the door

Verdict
    Exit 0 when the claim holds, 1 when it does not, and 2 on a usage error.
    Complexity: three links.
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
GUARD = re.compile(r"^-Wl,--require-defined=\S*heap_door_of_the_(?:base|c_library)_\S*$")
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


def check_guard(build: Path, ninja: str, other_arm: Path) -> list[str]:
    """Give a line for each part of the claim that does not hold."""
    words = link_words(build, ninja, GUARDED_PROGRAM)
    signs = [word for word in words if GUARD.match(word)]
    if len(signs) != 1:
        return [f"the link of {GUARDED_PROGRAM} names the sign of its arm {len(signs)} times, not one time"]
    both = [words[0], str(other_arm), *words[1:]]
    with tempfile.TemporaryDirectory(prefix="heap-door-link-") as name:
        directory = Path(name)
        control = link_into(build, words, directory)
        if control.returncode != 0:
            return [f"the control link of {GUARDED_PROGRAM} failed: {control.stderr.strip()[:600]}"]
        plant = link_into(build, [word for word in both if word not in signs], directory)
        if plant.returncode != 0:
            return [f"the link with the other arm and no sign failed: {plant.stderr.strip()[:600]}"]
        claim = link_into(build, both, directory)
    if claim.returncode == 0:
        return ["a link with the two bodies of the allocation door succeeded"]
    if not any(DUPLICATE.search(line) and DOOR_FUNCTION in line for line in claim.stderr.splitlines()):
        return [f"the link with the two bodies failed for another reason: {claim.stderr.strip()[:600]}"]
    return []


def main(arguments: Sequence[str]) -> int:
    """Run the three links of a build, and print the verdict."""
    parser = argparse.ArgumentParser(prog="check_heap_door_link.py")
    parser.add_argument("build", type=Path)
    parser.add_argument("ninja")
    parser.add_argument("other_arm", type=Path)
    try:
        options = parser.parse_args(arguments)
    except SystemExit:
        return 2
    try:
        problems = check_guard(options.build.resolve(), options.ninja, options.other_arm.resolve())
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

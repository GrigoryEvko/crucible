"""Check that each program holds one arm and one form of the allocation door.

usage: check_heap_door_link.py BUILD_DIR NINJA OTHER_ARM

Claim of the arm
    src/foundation/os/Heap.cpp holds two arms of the allocation door, and a
    program holds one of them (cmake/HeapDoor.cmake).  Each link of the
    library foundation names the sign of the arm of the build as a need, so a
    link that also holds a body of the other arm defines each function of the
    door two times.  Without that need, the linker takes the first body that
    it finds and gives no error.

Claim of the form
    foundation/core/Storage.h gives a unit with the define of the inline door
    another body of each inline function that holds a Box than a unit with no
    define.  A linker keeps one of the two bodies and gives no error.  So no
    program and no shared library holds a unit with the define together with a
    unit that reads the header without it.  The check reads the inputs of each
    link from build.ninja, the define from compile_commands.json, and the
    headers of a unit from the record of Ninja.  It reads only the outputs
    that the build made.  As a plant, it reads the program of the three links
    again, with the other form at its own unit, and it must refuse that one.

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
    Exit 0 when the claims hold, 1 when one does not, and 2 on a usage error.
    Complexity: three links, and linear in build.ninja and in the units of each
    program.
"""

from __future__ import annotations

import argparse
import json
import re
import shlex
import subprocess
import sys
import tempfile
from collections.abc import Mapping, Sequence
from pathlib import Path

GUARDED_PROGRAM = "test/foundation/test_core_heap"
GUARD = re.compile(r"^-Wl,--require-defined=\S*heap_door_of_the_(?:base|c_library)_\S*$")
# A function of the door that each of the two bodies defines.
DOOR_FUNCTION = "heap_take_words_"
DUPLICATE = re.compile(r"duplicate symbol|multiple definition", re.IGNORECASE)
# The define of the inline door, and the header that reads it.
INLINE_DEFINE = "-DCRUCIBLE_HEAP_DOOR_INLINE="
DOOR_HEADER = "/foundation/core/Storage.h"
LINK_RULE = re.compile(r"_(EXECUTABLE|SHARED_LIBRARY|SHARED_MODULE|MODULE_LIBRARY|STATIC_LIBRARY)_LINKER")
# The most programs that one report names.
MOST_NAMED = 4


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


def read_links(build: Path) -> tuple[dict[str, list[str]], list[str]]:
    """Give the objects and the archives of each link, and the programs and shared libraries that exist.

    Complexity: linear in build.ninja.
    """
    links: dict[str, list[str]] = {}
    images: list[str] = []
    with (build / "build.ninja").open(encoding="utf-8") as statements:
        for line in statements:
            if not line.startswith("build "):
                continue
            outputs, _, inputs = line[len("build ") :].partition(": ")
            rule = LINK_RULE.search(inputs.split(" ", 1)[0])
            if rule is None:
                continue
            output = outputs.split()[0]
            # The inputs after || order the build and are no part of the link.
            words = inputs.split(" || ")[0].split()
            links[output] = [word for word in words if word.endswith((".o", ".a"))]
            if rule[1] != "STATIC_LIBRARY" and (build / output).exists():
                images.append(output)
    return links, images


def units_of(image: str, links: Mapping[str, Sequence[str]]) -> set[str]:
    """Give the objects of a link, with the members of each archive that it names."""
    units: set[str] = set()
    archives = {image}
    waiting = [image]
    while waiting:
        for name in links.get(waiting.pop(), ()):
            if name.endswith(".o"):
                units.add(name)
            elif name not in archives:
                archives.add(name)
                waiting.append(name)
    return units


def door_readers(build: Path, ninja: str, units: Sequence[str]) -> set[str]:
    """Give the units whose record of Ninja names the header of the door.

    Raises:
        CheckError: If a unit has no record, so nothing tells its headers
    """
    if not units:
        return set()
    done = subprocess.run(
        [ninja, "-C", str(build), "-t", "deps", *units], capture_output=True, text=True, check=False
    )
    readers: set[str] = set()
    recorded: set[str] = set()
    unit = ""
    for line in done.stdout.splitlines():
        if line.startswith(" "):
            if line.endswith(DOOR_HEADER):
                readers.add(unit)
        elif ": #deps " in line:
            unit = line.split(": #deps ", 1)[0]
            recorded.add(unit)
    missing = sorted(set(units) - recorded)
    if missing:
        raise CheckError(f"ninja has no record of the headers of {missing[0]} and of {len(missing) - 1} other units")
    return readers


def mixed_images(
    build: Path, ninja: str, units: Mapping[str, set[str]], with_define: set[str]
) -> dict[str, list[str]]:
    """Give each image that holds the two forms of the door, with its units of the form with no define."""
    without = {
        image: held - with_define for image, held in units.items() if held & with_define and held - with_define
    }
    readers = door_readers(build, ninja, sorted(set().union(*without.values())))
    return {image: sorted(held & readers) for image, held in without.items() if held & readers}


def check_forms(build: Path, ninja: str) -> list[str]:
    """Give a line for each part of the claim of the form that does not hold."""
    commands = json.loads((build / "compile_commands.json").read_text(encoding="utf-8"))
    with_define = {
        str(Path(entry["output"]).relative_to(build)) if Path(entry["output"]).is_absolute() else entry["output"]
        for entry in commands
        if INLINE_DEFINE in entry["command"]
    }
    links, images = read_links(build)
    units = {image: units_of(image, links) for image in images}
    guarded = units.get(GUARDED_PROGRAM, set())
    own = {unit for unit in guarded if unit.startswith(f"{Path(GUARDED_PROGRAM).parent}/")}
    if not own:
        return [f"the check finds no unit of {GUARDED_PROGRAM} in build.ninja, so it can read no program"]
    if not mixed_images(build, ninja, {GUARDED_PROGRAM: guarded}, with_define ^ own):
        return [f"the check accepts {GUARDED_PROGRAM} with the other form of the door at its own unit"]
    mixed = mixed_images(build, ninja, units, with_define)
    if not mixed:
        return []
    unit = next(iter(mixed.values()))[0]
    names = ", ".join(sorted(mixed)[:MOST_NAMED])
    return [
        f"{len(mixed)} links hold units with the inline door and units that read {DOOR_HEADER[1:]} with no define, "
        f"such as {names}.  A unit of the second kind is {unit}.  Link its target with foundation, or keep the "
        "header out of the unit"
    ]


def main(arguments: Sequence[str]) -> int:
    """Check the two claims for a build, and print the verdict."""
    parser = argparse.ArgumentParser(prog="check_heap_door_link.py")
    parser.add_argument("build", type=Path)
    parser.add_argument("ninja")
    parser.add_argument("other_arm", type=Path)
    try:
        options = parser.parse_args(arguments)
    except SystemExit:
        return 2
    build = options.build.resolve()
    try:
        problems = check_guard(build, options.ninja, options.other_arm.resolve()) + check_forms(build, options.ninja)
    except CheckError as error:
        problems = [str(error)]
    for problem in problems:
        print(f"check_heap_door_link: {problem}")
    if problems:
        return 1
    print("check_heap_door_link: a link with the two bodies of the allocation door fails with a duplicate symbol.")
    print("check_heap_door_link: no program and no shared library holds the two forms of the door.")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

"""Check that a program that includes the typed entries of the memory floor does not link without its memory unit.

usage: check_memory_link.py BUILD_DIR NINJA PROBE_OBJECT

Claim
    A copy with a count that GCC does not know is a call of memmove.  The C
    library has a function of that name, so a program with no
    src/foundation/os/Memory.cpp would link and run the function of the C
    library.  Each unit that includes foundation/core/MemoryRuns.h names a
    variable that only that file defines, so the link must fail.

Links
    PROBE_OBJECT is the object of test/shape/memory_link.cpp.  Ninja gives the
    link command of a program of foundation, and the check takes the driver,
    the linker and the flags from it.  The check links the object three times
    into a temporary directory:
      control  a program with the memory unit.  It must succeed, and the program
               must run and end with 0
      program  a program without the memory unit.  It must fail
      library  a shared library without the memory unit.  It must fail
    Each of the two failures names the variable of the memory unit and no other
    undefined symbol.  So the reference refuses the link, and not a different
    function that the object needs.

Verdict
    Exit 0 when the claim holds, 1 when it does not, and 2 on a usage error.
    Complexity: three links and one run of the probe.
"""

from __future__ import annotations

import argparse
import re
import subprocess
import sys
import tempfile
from collections.abc import Sequence
from pathlib import Path

GUARDED_PROGRAM = "test/foundation/test_core_heap"
MEMORY_ARCHIVE = "libfoundation_memory.a"
SIGN = "foundation::os::detail::memory_starts_"
UNDEFINED = re.compile(r"undefined (?:hidden )?symbol: (.+)$|undefined reference to [`'](.+)'", re.MULTILINE)


def driver_words(words: Sequence[str]) -> list[str]:
    """Return the driver of a link command with its flags: no input, no output, no library and no file of the link."""
    flags = ("-f", "-B", "-O", "-m", "-pie", "-Wl,-z", "-Wl,--gc-sections")
    return [words[0], *(word for word in words[1:] if word.startswith(flags))]


def undefined_names(text: str) -> set[str]:
    """Return each symbol that the linker reports as undefined."""
    return {first or second for first, second in UNDEFINED.findall(text)}


def check_links(build: Path, ninja: str, probe: Path) -> list[str]:
    """Return a line for each part of the claim that does not hold."""
    from check_heap_door_link import link_words

    driver = driver_words(link_words(build, ninja, GUARDED_PROGRAM))
    unit = ["-Wl,--whole-archive", str(build / MEMORY_ARCHIVE), "-Wl,--no-whole-archive"]
    problems: list[str] = []
    with tempfile.TemporaryDirectory(prefix="memory-link-") as name:
        program, library = Path(name) / "program", Path(name) / "library.so"
        control = subprocess.run(
            [*driver, str(probe), *unit, "-o", str(program)], cwd=build, capture_output=True, text=True, check=False
        )
        if control.returncode != 0:
            return [f"the control link with the memory unit failed: {control.stderr.strip()[:600]}"]
        ended = subprocess.run([str(program)], capture_output=True, check=False).returncode
        if ended != 0:
            problems.append(f"the program of the control ended with {ended}, so its copy is wrong")
        for shown, words in (("program", ["-o", str(program)]), ("library", ["-shared", "-o", str(library)])):
            done = subprocess.run([*driver, str(probe), *words], cwd=build, capture_output=True, text=True, check=False)
            names = undefined_names(done.stderr)
            if done.returncode == 0:
                problems.append(f"the {shown} with no memory unit links, so it takes memmove from the C library")
            elif names != {SIGN}:
                problems.append(f"the {shown} with no memory unit names {sorted(names)}: {done.stderr.strip()[:400]}")
    return problems


def main(arguments: list[str]) -> int:
    """Link the probe, and print the verdict."""
    parser = argparse.ArgumentParser(prog="check_memory_link.py")
    parser.add_argument("build", type=Path)
    parser.add_argument("ninja")
    parser.add_argument("probe", type=Path)
    try:
        options = parser.parse_args(arguments)
    except SystemExit:
        return 2
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    problems = check_links(options.build.resolve(), options.ninja, options.probe.resolve())
    for problem in problems:
        print(f"check_memory_link: {problem}")
    if problems:
        return 1
    print(
        f"check_memory_link: a program and a shared library with the typed entries and no memory unit fail at {SIGN}, "
        "and the program with the unit runs."
    )
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

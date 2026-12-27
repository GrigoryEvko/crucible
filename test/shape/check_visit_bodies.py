"""Compile the probes of the visit in place of a stream ring, and count the copies of the body in each of them.

usage: check_visit_bodies.py BUILD_DIR SOURCE_ROOT

Probe
    test/shape/visit_bodies.cpp holds two pairs of functions.  Each function is
    one visit of fixy/concurrent/StreamRing.h, and the body of the visit is one
    call of read_items.  The first function of a pair visits a ring whose
    consumer takes the lines that it read, and the second one visits a ring of
    the same items that takes none.

Compile
    The probe compiles with its own command of the compile database of the
    build (source_codes of check_frames.py).  The check refuses a build at a
    level below -O2, so test/shape/CMakeLists.txt registers it only in a
    release build.

Verdict
    The first function of a pair must hold as many calls of read_items as the
    second one, and the second one must hold at least one.  A body in each arm
    of a test makes a large caller half as large again, and no measure of the
    rate shows it.  Exit 0 when each pair holds.  Exit 1 when one does not
    hold or the probe does not compile, and 2 on a usage error.  Complexity:
    one compile, one disassembly, and a walk linear in the instructions.
"""

from __future__ import annotations

import argparse
import sys
from pathlib import Path

PROBE_UNIT = "test/shape/visit_bodies.cpp"
PAIRS = (
    ("crucible::shape::visit_taken_wide", "crucible::shape::visit_left_wide"),
    ("crucible::shape::visit_taken_counted", "crucible::shape::visit_left_counted"),
)
BODY = "read_items"


def copies_of_body(codes: dict, part: str) -> int | None:
    """Return how often the one function whose name holds part calls the body, or None when no single function does."""
    from assay.guard.engines.elf import codegen_shapes as shapes

    names = [name for name in codes if part in name]
    if len(names) != 1:
        return None
    return sum(BODY in callee for callee in shapes.flow_of(codes[names[0]]).callees.values())


def verdict(copies: dict[str, int | None]) -> list[str]:
    """Return the problems of the pairs, where copies holds the count of the bodies of each probe."""
    problems: list[str] = []
    for taken, left in PAIRS:
        missing = [name for name in (taken, left) if copies[name] is None]
        if missing:
            problems += [f"the object of {PROBE_UNIT} holds no single function named {name}" for name in missing]
        elif copies[left] == 0:
            problems.append(f"{left} holds no call of {BODY}, so the check does not see the body of a visit")
        elif copies[taken] != copies[left]:
            problems.append(
                f"{taken} holds its body {copies[taken]} times, and {left} holds it {copies[left]} times.  Let the take of "
                "a line stand behind the body, and not in an arm with a second body"
            )
    return problems


def main(arguments: list[str]) -> int:
    """Compile the probe, count the bodies, and print the verdict."""
    parser = argparse.ArgumentParser(prog="check_visit_bodies.py")
    parser.add_argument("build", type=Path)
    parser.add_argument("root", type=Path)
    try:
        options = parser.parse_args(arguments)
    except SystemExit:
        return 2
    build, root = options.build.resolve(), options.root.resolve()
    sys.path.insert(0, str(root / "utils"))
    sys.path.insert(0, str(root / "test" / "shape"))
    from check_frames import source_codes

    try:
        codes = source_codes(build, PROBE_UNIT)
    except RuntimeError as problem:
        print(f"check_visit_bodies: {problem}")
        return 1
    copies = {name: copies_of_body(codes, name) for pair in PAIRS for name in pair}
    problems = verdict(copies)
    for problem in problems:
        print(f"check_visit_bodies: {problem}")
    if problems:
        return 1
    for taken, _ in PAIRS:
        print(f"check_visit_bodies: {taken} holds its body {copies[taken]} times, as a visit that takes no line does.")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

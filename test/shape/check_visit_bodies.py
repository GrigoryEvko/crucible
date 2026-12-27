"""Compile the probes of the visit in place of a stream ring, and count the copies of the body in each of them.

usage: check_visit_bodies.py BUILD_DIR SOURCE_ROOT

Probe
    test/shape/visit_bodies.cpp holds three functions.  Each function is one
    visit of fixy/concurrent/StreamRing.h, and the body of the visit is one call
    of read_items.  Two of them visit a ring whose consumer takes the lines that
    it read, with items of 24 and of 8 bytes.  The third one visits a ring of 8
    byte items that takes none.

Compile
    The probe compiles with its own command of the compile database of the
    build (source_codes of check_frames.py).  The check refuses a build at a
    level below -O2, so test/shape/CMakeLists.txt registers it only in a
    release build.

Verdict
    Each function must hold three calls of read_items: for the rest of a line
    where an earlier tail stands, for the whole lines, and for the items of a
    line that is not full.  A body in each arm of a test makes a large caller
    half as large again, and no measure of the rate shows it.  Exit 0 when each
    function holds.  Exit 1 when one does not hold or the probe does not
    compile, and 2 on a usage error.  Complexity: one compile, one disassembly,
    and a walk linear in the instructions.
"""

from __future__ import annotations

import argparse
import sys
from pathlib import Path

PROBE_UNIT = "test/shape/visit_bodies.cpp"
PROBES = (
    "crucible::shape::visit_taken_wide",
    "crucible::shape::visit_taken_counted",
    "crucible::shape::visit_left_counted",
)
BODY = "read_items"
# The copies of the body in each visit of a probe.
COPIES = 3


def copies_of_body(codes: dict, part: str) -> int | None:
    """Return how often the one function whose name holds part calls the body, or None when no single function does."""
    from assay.guard.engines.elf import codegen_shapes as shapes

    names = [name for name in codes if part in name]
    if len(names) != 1:
        return None
    return sum(BODY in callee for callee in shapes.flow_of(codes[names[0]]).callees.values())


def verdict(copies: dict[str, int | None]) -> list[str]:
    """Return the problems of the probes, where copies holds the count of the bodies of each probe."""
    missing = [name for name, count in copies.items() if count is None]
    if missing:
        return [f"the object of {PROBE_UNIT} holds no single function named {name}" for name in missing]
    return [
        f"{name} holds {count} calls of {BODY}, and a visit has {COPIES} copies of its body.  Let a step for a line, such as "
        "its take, stand behind the body, and not in an arm with one more body"
        for name, count in copies.items()
        if count != COPIES
    ]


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
    copies = {name: copies_of_body(codes, name) for name in PROBES}
    problems = verdict(copies)
    for problem in problems:
        print(f"check_visit_bodies: {problem}")
    if problems:
        return 1
    for name in PROBES:
        print(f"check_visit_bodies: {name} holds its body {COPIES} times.")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

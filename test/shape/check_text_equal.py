"""Compile the probes of the == of two texts, and check their calls and their counts of instructions.

usage: check_text_equal.py BUILD_DIR SOURCE_ROOT

Probe
    test/shape/text_equal.cpp holds three kinds of functions.
    is_prefix_of_letters<Count> compares a text with a text of Count
    characters that GCC knows.  find_option compares one text with ten names.
    is_same_text compares two texts whose counts only the run knows.

Compile
    The probe compiles with its own command of the compile database of the
    build (source_codes of check_frames.py).  The check refuses a build at a
    level below -O2, so test/shape/CMakeLists.txt registers it only in a
    release build.

Verdict
    A compare with a known text of at most 32 characters holds no call, and
    at most KNOWN_LIMIT instructions.  find_option holds no call, and at most
    OPTIONS_LIMIT instructions for its ten names.  is_same_text and the
    compare with a known text of 33 characters hold one call each, of
    EQUALITY, and at most RUN_LIMIT instructions.  The call of the known text
    of 33 characters is the control: it shows that the check sees a call.
    A loop over the characters in the caller passes no limit: GCC unrolls it
    or makes a vector loop of it, with 76 instructions and more at 20
    characters.  Exit 0 when each probe holds.  Exit 1 when one does not hold,
    the probe does not compile or the build is below -O2, and 2 on a usage
    error.  Complexity: one compile, one disassembly, and a walk linear in the
    instructions of the probes.
"""

from __future__ import annotations

import argparse
import sys
from pathlib import Path

PROBE_UNIT = "test/shape/text_equal.cpp"
KNOWN_FORM = "crucible::shape::is_prefix_of_letters<"
OPTIONS_FORM = "crucible::shape::find_option"
RUN_FORM = "crucible::shape::is_same_text"
EQUALITY = "foundation::os::detail::equate_bytes_out_"
# The counts of the known texts of the probe, and the largest one that stands in line (kInlineTextBytes of
# foundation/core/Text.h).
KNOWN_COUNTS = (1, 2, 3, 4, 7, 8, 13, 16, 20, 31, 32, 33)
INLINE_COUNT = 32
# The largest counts of instructions.  Each function gives its answer as a bool, and the hardened compare of the build
# makes that bool two times.
KNOWN_LIMIT = 25
OPTIONS_LIMIT = 110
RUN_LIMIT = 20


def shape_of(codes: dict, part: str) -> tuple[int, list[str]] | None:
    """Return the count of the instructions and the callee of each call of the one function whose name holds part.

    A name that no function or that two functions hold gives None.
    """
    from assay.guard.engines.elf import codegen_shapes as shapes

    names = [name for name in codes if part in name]
    if len(names) != 1:
        return None
    flow = shapes.flow_of(codes[names[0]])
    return sum(len(items) for items in flow.parts), sorted(flow.callees.values())


def problems_of(codes: dict, part: str, limit: int, calls: int) -> list[str]:
    """Return the problems of one probe: a count above limit, or other calls than `calls` calls of EQUALITY."""
    shape = shape_of(codes, part)
    if shape is None:
        return [f"the object of {PROBE_UNIT} holds no single function named {part}"]
    count, callees = shape
    problems = [f"{part}: {count} instructions, above the limit of {limit}"] if count > limit else []
    if len(callees) != calls or not all(callee.startswith(EQUALITY) for callee in callees):
        problems.append(f"{part}: the calls are {callees or 'none'}, and the probe claims {calls} of {EQUALITY}")
    return problems


def verdict(codes: dict) -> list[str]:
    """Return the problems of each probe (the verdict)."""
    problems: list[str] = []
    for count in KNOWN_COUNTS:
        is_in_line = count <= INLINE_COUNT
        limit, calls = (KNOWN_LIMIT, 0) if is_in_line else (RUN_LIMIT, 1)
        problems += problems_of(codes, f"{KNOWN_FORM}{count}ul>", limit, calls)
    problems += problems_of(codes, OPTIONS_FORM, OPTIONS_LIMIT, 0)
    problems += problems_of(codes, RUN_FORM, RUN_LIMIT, 1)
    return problems


def main(arguments: list[str]) -> int:
    """Compile the probes, read each function, and print the verdict."""
    parser = argparse.ArgumentParser(prog="check_text_equal.py")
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
        print(f"check_text_equal: {problem}")
        return 1
    problems = verdict(codes)
    for problem in problems:
        print(f"check_text_equal: {problem}")
    if problems:
        return 1
    known = [shape_of(codes, f"{KNOWN_FORM}{count}ul>") for count in KNOWN_COUNTS]
    counts = ", ".join(str(shape[0]) for shape in known if shape is not None)
    options_shape, run_shape = shape_of(codes, OPTIONS_FORM), shape_of(codes, RUN_FORM)
    print(
        f"check_text_equal: the compares with a known text of {', '.join(map(str, KNOWN_COUNTS))} characters hold "
        f"{counts} instructions, and only the last one holds a call.  {OPTIONS_FORM} holds "
        f"{options_shape[0] if options_shape else 0} instructions and no call, and {RUN_FORM} holds "
        f"{run_shape[0] if run_shape else 0} with one call."
    )
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

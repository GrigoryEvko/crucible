"""Compile the probes of the doors that copy and fill a run, and check their calls and their counts of instructions.

usage: check_run_doors.py BUILD_DIR SOURCE_ROOT

Probe
    test/shape/run_doors.cpp holds one function for each row of DOORS.  Each
    one is one call of one door, with the runs and the holders of its caller.

Compile
    The probe compiles with its own command of the compile database of the
    build (source_codes of check_frames.py).  The check refuses a build at a
    level below -O2, so test/shape/CMakeLists.txt registers it only in a
    release build.

Verdict
    Each function holds at most the count of its row, in its hot part and in
    its cold part.  A row with no callee holds no call: the door stands in
    line.  Each other row holds one call of its callee, and a call of GIVEN_UP,
    the end of the process for a run that its view gave up.  The rows with a
    callee are the control: they show that the check sees a call, and that a
    fact of the types picks the body.  Exit 0 when each row holds.  Exit 1 when
    one does not hold, the probe does not compile or the build is below -O2,
    and 2 on a usage error.  Complexity: one compile, one disassembly, and a
    walk linear in the instructions of the probes.
"""

from __future__ import annotations

import argparse
import sys
from dataclasses import dataclass
from pathlib import Path

PROBE_UNIT = "test/shape/run_doors.cpp"
NAMESPACE = "crucible::shape::"
BODIES = "foundation::os::detail::"
GIVEN_UP = "foundation::core::detail::report_given_up_run_"


@dataclass(frozen=True, slots=True)
class Door:
    """The row of one probe: its name, the most instructions that it holds, and a part of the name of its one callee."""

    name: str
    limit: int
    callee: str | None = None


# The largest count of the levels x86-64-v2, x86-64-v3 and x86-64-v4.
DOORS = (
    Door("copy_two_small_views", 10),
    Door("copy_two_large_views", 3, "memmove"),
    Door("copy_two_counted_views", 14, "memmove"),
    Door("copy_two_small_frames", 10),
    Door("copy_two_large_frames", 3, BODIES + "copy_apart_by_fact_out_"),
    Door("copy_two_frames_through_caches", 3, BODIES + "copy_apart_through_caches_out_"),
    Door("copy_two_frames_past_caches", 9, BODIES + "copy_apart_past_caches_out_"),
    Door("copy_view_into_frame", 13, "memmove"),
    Door("copy_inside_run", 48, "memmove"),
    Door("copy_into_small_array", 10),
    Door("copy_window_into_array", 19, "memmove"),
    Door("copy_prefix_into_array", 19, "memmove"),
    Door("put_run_into_lease", 25, "memmove"),
    Door("fill_bytes", 5, "memset"),
    Door("fill_bytes_past_caches", 5, BODIES + "fill_past_caches_out_"),
    Door("fill_small_words", 8),
    Door("fill_words_with_zero", 4, "memset"),
    Door("fill_words", 2, BODIES + "fill_words_out_"),
    Door("fill_half_words", 2, BODIES + "fill_words_out_"),
    Door("fill_pairs", 2, "::fill_elements_out_<"),
    Door("clear_key", 7),
    Door("clear_run", 11, "memset"),
)


def shape_of(code) -> tuple[int, list[str]]:
    """Return the count of the instructions of a function, and each callee other than GIVEN_UP."""
    from assay.guard.engines.elf import codegen_shapes as shapes

    flow = shapes.flow_of(code)
    callees = sorted(callee for callee in flow.callees.values() if not callee.startswith(GIVEN_UP))
    return sum(len(items) for items in flow.parts), callees


def problems_of(codes: dict, door: Door) -> list[str]:
    """Return the problems of one row: no function, a count above its limit, or other calls than the one of the row."""
    code = codes.get(NAMESPACE + door.name)
    if code is None:
        return [f"the object of {PROBE_UNIT} holds no function {door.name}"]
    count, callees = shape_of(code)
    problems = [f"{door.name}: {count} instructions, above the limit of {door.limit}"] if count > door.limit else []
    is_one_call = door.callee is not None and len(callees) == 1 and door.callee in callees[0]
    if callees and not is_one_call or not callees and door.callee is not None:
        problems.append(f"{door.name}: the calls are {callees or 'none'}, and the row claims {door.callee or 'none'}")
    return problems


def main(arguments: list[str]) -> int:
    """Compile the probes, read each row, and print the verdict."""
    parser = argparse.ArgumentParser(prog="check_run_doors.py")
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
        print(f"check_run_doors: {problem}")
        return 1
    problems = [problem for door in DOORS for problem in problems_of(codes, door)]
    for problem in problems:
        print(f"check_run_doors: {problem}")
    if problems:
        return 1
    counts = ", ".join(f"{door.name} {shape_of(codes[NAMESPACE + door.name])[0]}" for door in DOORS)
    print(f"check_run_doors: each of the {len(DOORS)} rows holds.  The counts of the instructions: {counts}.")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

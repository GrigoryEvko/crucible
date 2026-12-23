"""Compile the probes of a copy of a constant count, and check that no two of its stores overlap.

usage: check_constant_copy.py BUILD_DIR SOURCE_ROOT

Probe
    test/shape/constant_copy.cpp holds a relay for each count of COUNTS, and one control.  A relay copies an item into
    its frame with copy_fixed of foundation/core/MemoryRuns.h, and it copies the item out of the frame with the same
    call right after.

Compile
    The probe compiles with its own command of the compile database of the build (source_codes of check_frames.py).
    The check refuses a build at a level below -O2, so test/shape/CMakeLists.txt registers it only in a release build.

Overlap
    A core forwards a load from its store queue only when one store holds each byte of the load.  When two stores of a
    copy share a byte, the next load of the bytes of the first store needs both stores, so it waits until they leave
    the queue.  The check reads each store and each load with an address in the frame (frame_accesses of
    check_fresh_push.py).  It refuses two stores that share a byte, and a load that no single store covers.

Verdict
    No relay may hold an overlap.  The stores of a relay must cover at least the bytes of its item, so an item that
    never reached the frame proves nothing.  The control relay_by_compiler must hold an overlap, which shows that the
    check sees one.  Exit 0 when all hold.  Exit 1 when one does not hold, the probe does not compile or the build is
    below -O2, and 2 on a usage error.  Complexity: one compile, one disassembly, and the square of the accesses of
    each function.
"""

from __future__ import annotations

import argparse
import sys
from itertools import combinations
from pathlib import Path

PROBE_UNIT = "test/shape/constant_copy.cpp"
CONTROL = "relay_by_compiler"
# The bytes of the item of each relay.
COUNTS = {
    "relay_24_apart": 24,
    "relay_24_overlap": 24,
    "relay_28_apart": 28,
    "relay_40_apart": 40,
    "relay_48_apart": 48,
    "relay_56_overlap": 56,
}


def overlaps(code) -> list[str]:
    """Return each pair of stores of the frame that share a byte, and each load that waits (the overlap)."""
    from check_fresh_push import frame_accesses, wide_loads

    stores, _ = frame_accesses(code)
    found = [
        f"two stores share a byte: {left.shown} and {right.shown}"
        for left, right in combinations(stores, 2)
        if left.meets(right)
    ]
    return found + [f"a load needs more than one store: {shown}" for shown in wide_loads(code)]


def verdict(codes: dict) -> list[str]:
    """Return the problems of the relays and of the control (the verdict)."""
    from check_fresh_push import code_of, frame_accesses

    problems: list[str] = []
    for name, count in COUNTS.items():
        code = code_of(codes, name)
        if code is None:
            problems.append(f"the object of {PROBE_UNIT} holds no single function named {name}")
            continue
        stores, _ = frame_accesses(code)
        stored = sum(store.width for store in stores)
        if stored < count:
            problems.append(f"{name} stores {stored} bytes into its frame, and its item has {count}")
        problems += [f"{name}: {found}" for found in overlaps(code)]
    control = code_of(codes, CONTROL)
    if control is None or not overlaps(control):
        problems.append(f"{CONTROL} holds no overlap, so the control does not show that the check sees one")
    return problems


def main(arguments: list[str]) -> int:
    """Compile the probe, read its functions, and print the verdict."""
    parser = argparse.ArgumentParser(prog="check_constant_copy.py")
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
        problems = verdict(source_codes(build, PROBE_UNIT))
    except RuntimeError as problem:
        print(f"check_constant_copy: {problem}")
        return 1
    for problem in problems:
        print(f"check_constant_copy: {problem}")
    if problems:
        return 1
    print(f"check_constant_copy: {len(COUNTS)} relays hold no overlap, and the control {CONTROL} holds one.")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

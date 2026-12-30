"""Compile the probes of the SPSC ring, and check the loop of an empty pop and the cold reload of a full push.

usage: check_spsc_pop.py BUILD_DIR SOURCE_ROOT

Probe
    test/shape/spsc_pop.cpp holds five functions.  wait_for_item spins on
    try_pop_proven of fixy/concurrent/SpscRing.h until the ring gives an
    item, as a consumer that waits does.  wait_for_streamed_item does the same
    on fixy/concurrent/StreamRing.h.  wait_for_room spins on try_push_proven
    of the first ring until the ring has room.  take_item_with_lines_ahead and
    take_item_past_the_limit are one deferred pop each, with an interval of
    eight lines of cells and with one of 32 lines.

Compile
    The probe compiles with its own command of the compile database of the
    build (source_codes of check_frames.py).  The check refuses a build at a
    level below -O2, so test/shape/CMakeLists.txt registers it only in a
    release build.

Steady loop
    A steady loop is a loop of the hot part of a function with no branch into
    the cold part (steady_loops of check_session_send.py).  A pop that
    reloads the head in a cold call has no steady loop, because the path of
    its empty pop goes through the cold part.  A pop that reloads the head in
    line has a steady loop, and that loop holds no call.

Verdict
    Each function of POP_FORMS must have at least one steady loop, and no steady
    loop of it may hold a call or a jump to another function.  wait_for_room must
    call the cold reload of the tail (TAIL_RELOAD), in its hot part or in its cold
    part.  That control shows that the check reads the calls of the object,
    and that a full push keeps its cold reload.  Each function of REQUEST_FORMS
    holds a prefetch or none, as the table says (the lines ahead of
    fixy/concurrent/SpscRing.h).  Exit 0 when each holds.  Exit 1
    when one does not hold, the probe does not compile or the build is below
    -O2, and 2 on a usage error.  Complexity: one compile, one disassembly, and
    a walk linear in the edges of each loop and in the calls of the control.
"""

from __future__ import annotations

import argparse
import sys
from pathlib import Path

PROBE_UNIT = "test/shape/spsc_pop.cpp"
POP_FORMS = ("crucible::shape::wait_for_item", "crucible::shape::wait_for_streamed_item")
PUSH_CONTROL = "crucible::shape::wait_for_room"
TAIL_RELOAD = "load_tail_"
# The deferred pops, and whether each one asks for the lines ahead.
REQUEST_FORMS = {
    "crucible::shape::take_item_with_lines_ahead": True,
    "crucible::shape::take_item_past_the_limit": False,
}


def code_of(codes: dict, part: str) -> tuple[str, object] | None:
    """Return the name and the code of the one function of the object whose name holds part, or None."""
    names = sorted(name for name in codes if part in name)
    return (names[0], codes[names[0]]) if len(names) == 1 else None


def loop_calls(code) -> tuple[int, list[str]]:
    """Return the count of the steady loops of a function, and each call or jump to another function in them."""
    from assay.guard.engines.elf import codegen_shapes as shapes
    from check_session_send import steady_loops

    flow = shapes.flow_of(code)
    loops = steady_loops(code)
    found: list[str] = []
    for body in loops:
        for place in body:
            instruction = flow.parts[0][place[1]]
            callee = flow.callees.get(place)
            if callee is not None or instruction.mnemonic == "call":
                found.append(f"a call of {callee or 'an unknown callee'}: {instruction.shown}")
    return len(loops), sorted(set(found))


def callees_of(code) -> list[str]:
    """Return the callee of each call and each jump to another function, in each part of a function."""
    from assay.guard.engines.elf import codegen_shapes as shapes

    return sorted(set(shapes.flow_of(code).callees.values()))


def count_requests(code) -> int:
    """Return the count of the prefetch instructions of a function, in each of its parts."""
    from assay.guard.engines.elf import codegen_shapes as shapes

    return sum(instruction.mnemonic.startswith("prefetch") for part in shapes.flow_of(code).parts for instruction in part)


def verdict(codes: dict) -> list[str]:
    """Return the problems of the probes (the verdict)."""
    problems: list[str] = []
    for name in POP_FORMS:
        pop = code_of(codes, name)
        if pop is None:
            problems.append(f"the object of {PROBE_UNIT} holds no single function named {name}")
            continue
        loops, calls = loop_calls(pop[1])
        if loops == 0:
            problems.append(
                f"{name} has no steady loop: the empty pop goes through the cold part, so its look at the producer is "
                "not in line"
            )
        problems += [f"{name}: the steady loop of the empty pop holds {item}" for item in calls]
    push = code_of(codes, PUSH_CONTROL)
    if push is None:
        problems.append(f"the object of {PROBE_UNIT} holds no single function named {PUSH_CONTROL}")
    elif not any(TAIL_RELOAD in callee for callee in callees_of(push[1])):
        problems.append(
            f"{PUSH_CONTROL} holds no call of {TAIL_RELOAD}, so the control does not show that the check sees a call"
        )
    for name, should_ask in REQUEST_FORMS.items():
        pop = code_of(codes, name)
        if pop is None:
            problems.append(f"the object of {PROBE_UNIT} holds no single function named {name}")
        elif (requests := count_requests(pop[1])) == 0 and should_ask:
            problems.append(f"{name} holds no prefetch, so a full ring waits for each line of its cells")
        elif requests != 0 and not should_ask:
            problems.append(f"{name} holds {requests} prefetch(es), and its interval has more lines than the limit")
    return problems


def main(arguments: list[str]) -> int:
    """Compile the probe, read its functions, and print the verdict."""
    parser = argparse.ArgumentParser(prog="check_spsc_pop.py")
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
        print(f"check_spsc_pop: {problem}")
        return 1
    problems = verdict(codes)
    for problem in problems:
        print(f"check_spsc_pop: {problem}")
    if problems:
        return 1
    for name in POP_FORMS:
        pop = code_of(codes, name)
        loops, _ = loop_calls(pop[1]) if pop is not None else (0, [])
        print(f"check_spsc_pop: {name} has {loops} steady loop(s) with no call.")
    print(f"check_spsc_pop: the control {PUSH_CONTROL} calls {TAIL_RELOAD}.")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

"""Compile the loops over a type that states a bound, and check that no step of a vector loop tests the bound.

usage: check_bound_loops.py BUILD_DIR SOURCE_ROOT

Claim
    A type such as Ranged states its bound to the optimizer with an assume at
    each read.  GCC 16 turns an assume of a plain comparison into a branch to
    unreachable code.  The vectorizer keeps this branch, so each step of the
    loop does a compare, a test and a jump more.  An assume that calls a
    predicate leaves no branch, but some later checks of the value then stay.
    A door of a branded scope that reads or writes an element at a proven index
    has no check, so it states no bound.

    get() of a View states that the element is an object, so its Option takes
    no test of a null address.  An assume about the first element of the run
    leaves the test of each other element in the loop.

Rows
    Each row of LOOPS names a function of test/shape/bound_loops.cpp and one of
    these:
      a plain function  the vector loop holds one jump, its own end, and at
                        most the instructions of the loop of that function
      CLEAN             the vector loop holds one jump, its own end.  The read
                        of a stored number states its bound, and GCC can then
                        take one more counter for the address.
      BRANCHED          the vector loop holds more than one jump, or the
                        function has no vector loop.  compared_sum is the
                        control: it shows that the check sees the branch of an
                        assume.  index_sum states the known cost of raw() of an
                        Index in a loop over stored indexes.  When raw() gets a
                        form with no branch, its row becomes CLEAN.

Loop
    The vector loop of a function is the shortest run of its hot part from the
    target of a backward jump to that jump that adds a vector (loop_runs() of
    check_alloc_loops.py).

Compile
    The source compiles with its own command of the compile database of the
    build (compile_source() of check_alloc_loops.py).  The check refuses a
    build at a level below -O2, so test/shape/CMakeLists.txt registers it only
    in a release build.

Verdict
    Exit 0 when each row holds.  Exit 1 when a row does not hold, a function
    is missing, the source does not compile or the build is below -O2, and 2 on
    a usage error.  Complexity: one compile and one disassembly, and a walk
    linear in the instructions of each function.
"""

from __future__ import annotations

import argparse
import sys
from pathlib import Path

SOURCE = "test/shape/bound_loops.cpp"
VECTOR_ADDS = ("paddd", "vpaddd")
CLEAN = "clean"
BRANCHED = "branched"
LOOPS = {
    "crucible::shape::plain_sum": CLEAN,
    "crucible::shape::ranged_sum": CLEAN,
    "crucible::shape::place_sum": "crucible::shape::plain_sum",
    "crucible::shape::scope_dot": "crucible::shape::plain_dot",
    "crucible::shape::scope_step": "crucible::shape::plain_step",
    "crucible::shape::gotten_sum": "crucible::shape::plain_sum",
    "crucible::shape::live_count_sum": CLEAN,
    "crucible::shape::live_run_sum": CLEAN,
    "crucible::shape::index_sum": BRANCHED,
    "crucible::shape::compared_sum": BRANCHED,
}


def vector_loop(flow) -> list | None:
    """Return the instructions of the shortest loop that adds a vector, or None when the function has none."""
    from check_alloc_loops import loop_runs

    for first, last in loop_runs(flow, include_jmp=False):
        body = flow.parts[0][first : last + 1]
        if any(item.mnemonic in VECTOR_ADDS for item in body):
            return list(body)
    return None


def loop_problems(name: str, kind: str, body: list | None) -> list[str]:
    """Return the problems of the jumps of the vector loop of one function (the rows)."""
    jumps = [item.shown for item in body if item.is_jump] if body is not None else []
    if kind == BRANCHED:
        if body is None or len(jumps) > 1:
            return []
        return [f"{name} has a vector loop with no branch of its assume, so its row does not hold"]
    if body is None:
        return [f"{name} has no vector loop"]
    return [f"the vector loop of {name} holds a jump that is not its end: {shown}" for shown in jumps[:-1]]


def length_problems(name: str, body: list | None, plain: list | None) -> list[str]:
    """Return the problem of a vector loop that is longer than the loop of its plain function."""
    if plain is None:
        return [f"the plain function of {name} has no vector loop"]
    if body is None or len(body) <= len(plain):
        return []
    return [f"the vector loop of {name} holds {len(body)} instructions, and the plain loop {len(plain)}"]


def check_loops(build: Path) -> list[str]:
    """Return the problems of each row of LOOPS.  Complexity: one compile."""
    from assay.guard.engines.elf import codegen_shapes as shapes
    from check_frames import source_codes

    codes = source_codes(build, SOURCE)
    problems: list[str] = []

    def loop_of(part: str) -> list | None:
        """Return the vector loop of the one function whose name holds part."""
        names = [name for name in codes if part in name]
        if len(names) != 1:
            problems.append(f"the object of {SOURCE} holds {len(names)} functions named {part}, not one")
            return None
        return vector_loop(shapes.flow_of(codes[names[0]]))

    for name, kind in LOOPS.items():
        body = loop_of(name)
        problems += loop_problems(name, kind, body)
        if kind not in (CLEAN, BRANCHED):
            problems += length_problems(name, body, loop_of(kind))
    return problems


def main(arguments: list[str]) -> int:
    """Compile the probes, check the vector loop of each, and print the verdict."""
    parser = argparse.ArgumentParser(prog="check_bound_loops.py")
    parser.add_argument("build", type=Path)
    parser.add_argument("root", type=Path)
    try:
        options = parser.parse_args(arguments)
    except SystemExit:
        return 2
    build, root = options.build.resolve(), options.root.resolve()
    sys.path.insert(0, str(root / "utils"))
    sys.path.insert(0, str(root / "test" / "shape"))
    try:
        problems = check_loops(build)
    except RuntimeError as problem:
        print(f"check_bound_loops: {problem}")
        return 1
    for problem in problems:
        print(f"check_bound_loops: {problem}")
    if problems:
        return 1
    clean = [name for name, kind in LOOPS.items() if kind != BRANCHED]
    print(f"check_bound_loops: the vector loops of {', '.join(clean)} hold one jump each, and the control holds more.")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

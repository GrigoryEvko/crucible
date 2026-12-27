"""Compile the loops over a type that states a bound, and check that no step of a vector loop tests the bound.

usage: check_bound_loops.py BUILD_DIR SOURCE_ROOT

Claim
    A type such as Ranged states its bound to the optimizer with an assume at
    each read.  GCC 16 turns an assume of a plain comparison into a branch to
    unreachable code.  The vectorizer keeps this branch, so each step of the
    loop does a compare, a test and a jump more.  An assume that calls a
    predicate gives the same bound and leaves no branch.

Rows
    Each row of LOOPS names a function of test/shape/bound_loops.cpp and the
    jumps of its vector loop:
      clean     the vector loop holds one jump, its own end
      branched  the vector loop holds more than one jump, or the function has
                no vector loop.  Such a row is the control: it shows that the
                check sees the branch of an assume.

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


def loop_problems(name: str, kind: str, flow) -> list[str]:
    """Return the problems of the vector loop of one function against its row (the rows)."""
    body = vector_loop(flow)
    jumps = [item.shown for item in body if item.is_jump] if body is not None else []
    if kind == BRANCHED:
        if body is None or len(jumps) > 1:
            return []
        return [f"{name} has a vector loop with no branch of its assume, so the control does not hold"]
    if body is None:
        return [f"{name} has no vector loop"]
    return [f"the vector loop of {name} holds a jump that is not its end: {shown}" for shown in jumps[:-1]]


def check_loops(build: Path) -> list[str]:
    """Return the problems of each row of LOOPS.  Complexity: one compile."""
    from assay.guard.engines.elf import codegen_shapes as shapes
    from check_frames import source_codes

    codes = source_codes(build, SOURCE)
    problems: list[str] = []
    for part, kind in LOOPS.items():
        names = sorted(name for name in codes if part in name)
        if not names:
            problems.append(f"the object of {SOURCE} holds no function named {part}")
        for name in names:
            problems += loop_problems(name, kind, shapes.flow_of(codes[name]))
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
    clean = [name for name, kind in LOOPS.items() if kind == CLEAN]
    print(f"check_bound_loops: the vector loops of {', '.join(clean)} hold one jump each, and the control holds more.")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

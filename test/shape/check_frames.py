"""Compile the units of the hot paths, and check the frame that the entry block of each listed function builds.

usage: check_frames.py BUILD_DIR SOURCE_ROOT

Rows
    Each row of FRAMES names a source, a part of the name of a function in
    the object of that source, and the frame that its entry block builds:
      lean    no push of a callee-saved register and no realignment of the
              stack.  A push of rbp for the frame pointer is part of a lean
              frame.
      heavy   at least one push of a callee-saved register or one
              realignment of the stack.  Such a row is a control: it shows
              that the check reads the frame of a function, so a lean row
              cannot pass on code that the check does not read.

    dispatch  dispatch_frame_probe of test/shape/hot_frames.cpp, one call of
              Vigil::dispatch_op, builds a lean frame.  Its replay of an op
              copies no record, and the copy of the records of the record
              path is a call (ReservedRing::copy_run_).  When the copy
              inlines, each replay op saves six registers and aligns the stack
              for the copy that it does not run, about 16 instructions and 7
              cycles.
    control   saved_frame_control of test/shape/hot_frames.cpp keeps five
              arguments live across a call, so it saves registers (the
              control of the dispatch row).

Entry block
    The entry block of a function is the run of its hot part from its first
    instruction to its first jump, call or return.  GCC puts the saves of the
    registers that the whole function uses, and the realignment of the stack,
    in that run.  A save that only one path needs can move past a branch
    (shrink-wrapping), and the check does not count it.

Compile
    Each source compiles with its own command of the compile database of the
    build (compile_source of check_alloc_loops.py).  A build at a level below
    -O2 gives the exit SKIPPED.

Verdict
    Exit 0 when each row holds.  Exit 1 when a row does not hold, a function
    is missing or a source does not compile, 2 on a usage error, 77 for a
    skip.  Complexity: one compile and one disassembly for each source, and a
    walk linear in the instructions of each entry block.
"""

from __future__ import annotations

import argparse
import sys
import tempfile
from dataclasses import dataclass
from pathlib import Path

SKIPPED = 77
CALLEE_SAVED = frozenset({"rbx", "r12", "r13", "r14", "r15"})
STACK_POINTER = "rsp"
LEAN = "lean"
HEAVY = "heavy"


@dataclass(frozen=True, slots=True)
class FrameRow:
    """One row of FRAMES: the source, a part of the name of the function, the frame of its entry block, the claim."""

    source: str
    part: str
    frame: str
    claim: str


HOT_FRAMES = "test/shape/hot_frames.cpp"
FRAMES = (
    FrameRow(HOT_FRAMES, "crucible::shape::dispatch_frame_probe", LEAN, "a call of Vigil::dispatch_op"),
    FrameRow(HOT_FRAMES, "crucible::shape::saved_frame_control", HEAVY, "five values live across a call, the control"),
)


def entry_block(code) -> list:
    """Return the instructions of the hot part of a function from its first instruction to its first jump or call.

    The jump, the call or the return that ends the block is not part of it.
    """
    block = []
    for instruction in code.hot.instructions if code.hot is not None else ():
        if instruction.is_jump or instruction.mnemonic.startswith(("call", "ret")):
            break
        block.append(instruction)
    return block


def register_operand(instruction, position: int) -> str | None:
    """Return the name of the register at an operand position of an instruction, or None for another operand."""
    from assay.readers import objdump

    if position >= len(instruction.operands):
        return None
    operand = instruction.operands[position]
    return operand.name if isinstance(operand, objdump.Register) else None


def frame_problems(row: FrameRow, name: str, block: list) -> list[str]:
    """Return the problems of the entry block of one function against its row (the rows).

    The reader gives the operands in the Intel order, so the destination of an and is the first operand.
    """
    saves = [item.shown for item in block if item.mnemonic == "push" and register_operand(item, 0) in CALLEE_SAVED]
    aligns = [item.shown for item in block if item.mnemonic == "and" and register_operand(item, 0) == STACK_POINTER]
    if row.frame == HEAVY:
        if saves or aligns:
            return []
        problem = f"{name}, {row.claim}, saves no register and does not realign the stack in its entry block"
        return [f"{problem}, so the control does not hold"]
    return [f"{name}, {row.claim}, saves a register in its entry block: {item}" for item in saves] + [
        f"{name}, {row.claim}, realigns the stack in its entry block: {item}" for item in aligns
    ]


def source_codes(build: Path, source: str) -> dict:
    """Compile one source with its command of the build, and return the code of each function of its object."""
    from assay.guard.engines.elf import codegen_shapes as shapes
    from check_alloc_loops import compile_source

    with tempfile.TemporaryDirectory(prefix="frames-") as scratch:
        obj = Path(scratch) / "unit.o"
        compile_source(build, source, None, obj)
        return shapes.codes_of(shapes.disassembled(obj))


def check_rows(build: Path) -> list[str]:
    """Return the problems of each row of FRAMES.  Complexity: one compile for each source of the rows."""
    codes_by_source = {source: source_codes(build, source) for source in dict.fromkeys(row.source for row in FRAMES)}
    problems: list[str] = []
    for row in FRAMES:
        codes = codes_by_source[row.source]
        names = sorted(name for name in codes if row.part in name)
        if not names:
            problems.append(f"the object of {row.source} holds no function named {row.part}")
        for name in names:
            problems += frame_problems(row, name, entry_block(codes[name]))
    return problems


def main(arguments: list[str]) -> int:
    """Compile the source of each row, check the entry block of each listed function, and print the verdict."""
    parser = argparse.ArgumentParser(prog="check_frames.py")
    parser.add_argument("build", type=Path)
    parser.add_argument("root", type=Path)
    try:
        options = parser.parse_args(arguments)
    except SystemExit:
        return 2
    build, root = options.build.resolve(), options.root.resolve()
    sys.path.insert(0, str(root / "utils"))
    sys.path.insert(0, str(root / "test" / "shape"))
    from check_alloc_loops import Skip

    try:
        problems = check_rows(build)
    except Skip as reason:
        print(f"check_frames: SKIPPED: {reason}")
        return SKIPPED
    except RuntimeError as problem:
        print(f"check_frames: {problem}")
        return 1
    for problem in problems:
        print(f"check_frames: {problem}")
    if problems:
        return 1
    print(f"check_frames: each of the {len(FRAMES)} rows holds: {', '.join(row.claim for row in FRAMES)}.")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

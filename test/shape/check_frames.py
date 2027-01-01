"""Compile the units of the hot paths, and check the frame that the entry block of each listed function builds.

usage: check_frames.py BUILD_DIR SOURCE_ROOT

Rows
    Each row of FRAMES names a source, a part of the name of a function in
    the object of that source, and the frame that the function builds.  The
    first four kinds read the entry block, and the other two read each
    instruction:
      lean    no save of a register (the saves) and no realignment of the
              stack.  A push of rbp for the frame pointer is part of a lean
              frame.
      heavy   at least one save of a register or one realignment of the
              stack.
      moved   at least one save of a register by a mov.
      few     at most MOST_SAVES saves of a register, and no realignment of
              the stack.
      leaf    no call.  A function that keeps an array in its frame calls
              __stack_chk_fail after the test of its canary, so no array
              stands in the frame of a leaf.
      calling at least one call.
    A control is a heavy row or a moved row of a function that must save, or a
    calling row of a function that keeps an array in its frame.  The
    controls show that the check reads the frame of a function and each form of
    a save, so a lean row cannot pass on code that the check does not read.

    dispatch  dispatch_frame_probe of test/shape/hot_frames.cpp, one call of
              Vigil::dispatch_op, builds a lean frame.  The record of an op
              copies its records with a call (ReservedRing::copy_run_), so it
              keeps values in callee-saved registers, and it is a call of its
              own (Vigil::record_dispatched_).  In one frame with the replay,
              each replay op saves registers for the copy that it does not
              run.
    built     built_frame_probe of test/shape/hot_frames.cpp, one call of
              Vigil::dispatch_built_op, saves at most two registers at its
              entry.  Each replayed op pays them.  The record of an op takes
              five callee-saved registers.  In the preset release, on a host
              with AVX-512, each save stands behind the branch to the record,
              so the entry saves none.  At the level x86-64-v3, GCC saves two
              of them at the entry.  When both save none, the row becomes a
              lean row.
    meta      meta_read_probe of test/shape/hot_frames.cpp, one read_meta of
              crucible/Serialize.h, is a leaf.  The descriptor comes from its
              image without a copy of the fields.  A copy goes through the
              frame: narrow stores of the small fields, and then wide loads
              that wait for them.
    controls saved_frame_control of test/shape/hot_frames.cpp keeps five
              arguments live across a call, so it pushes registers.
              two_arm_control keeps one argument live across a call on each of
              its two arms and more on one arm, so it moves the register of the
              first to the stack.  array_frame_control keeps an array in its
              frame, so it calls __stack_chk_fail.

Saves
    A save is a push of a callee-saved register, or a mov that stores a
    register to the frame when the block did not write the register before it.
    GCC writes a mov when only a part of the paths needs some of the registers
    (separate shrink-wrapping).  Such a register is callee-saved, or it is r10.
    GCC keeps r10 for the realignment of the stack, and it saves r10 also for a
    frame that it does not realign in the end.
    A store of a register that the block wrote before it is no save.  The
    canary of the stack goes to its place through such a register.  A store of
    a register that holds an argument is no save too.

Entry block
    The entry block of a function is the run of its hot part from its first
    instruction to its first jump, call or return.  GCC puts the saves of the
    registers that the whole function uses, and the realignment of the stack,
    in that run.  A save that only one path needs can move past a branch
    (shrink-wrapping), and the check does not count it.

Compile
    Each source compiles with its own command of the compile database of the
    build (compile_source of check_alloc_loops.py).  The check refuses a build
    at a level below -O2, so test/shape/CMakeLists.txt registers it only in a
    release build.

Verdict
    Exit 0 when each row holds.  Exit 1 when a row does not hold, a function
    is missing, a source does not compile or the build is below -O2, and 2 on
    a usage error.  Complexity: one compile and one disassembly for each
    source, and a walk linear in the instructions of each entry block.
"""

from __future__ import annotations

import argparse
import sys
import tempfile
from dataclasses import dataclass
from pathlib import Path

CALLEE_SAVED = frozenset({"rbx", "r12", "r13", "r14", "r15"})
# The registers whose store to the frame can be a save (the saves).
SAVED_BY_MOVE = CALLEE_SAVED | {"r10"}
# Each name of a part of a register of SAVED_BY_MOVE, with the name of the whole register.
WHOLE_REGISTER = {f"{name}{part}": name for name in SAVED_BY_MOVE - {"rbx"} for part in ("", "d", "w", "b")} | dict.fromkeys(
    ("rbx", "ebx", "bx", "bl", "bh"), "rbx"
)
STACK_POINTER = "rsp"
FRAME_REGISTERS = frozenset({STACK_POINTER, "rbp"})
# The instructions that read their first operand and do not write it.
READERS = frozenset({"cmp", "test", "push"})
LEAN = "lean"
HEAVY = "heavy"
MOVED = "moved"
FEW = "few"
# The most saves of the entry block of a few row.
MOST_SAVES = 2
LEAF = "leaf"
CALLING = "calling"


@dataclass(frozen=True, slots=True)
class FrameRow:
    """One row of FRAMES: the source, a part of the name of the function, the kind of its frame, the claim."""

    source: str
    part: str
    frame: str
    claim: str


HOT_FRAMES = "test/shape/hot_frames.cpp"
FRAMES = (
    FrameRow(HOT_FRAMES, "crucible::shape::dispatch_frame_probe", LEAN, "a call of Vigil::dispatch_op"),
    FrameRow(HOT_FRAMES, "crucible::shape::built_frame_probe", FEW, "a call of Vigil::dispatch_built_op"),
    FrameRow(HOT_FRAMES, "crucible::shape::saved_frame_control", HEAVY, "five values live across a call, the control"),
    FrameRow(HOT_FRAMES, "crucible::shape::two_arm_control", MOVED, "a save that one arm does not share, the control"),
    FrameRow(HOT_FRAMES, "crucible::shape::meta_read_probe", LEAF, "a call of read_meta"),
    FrameRow(HOT_FRAMES, "crucible::shape::array_frame_control", CALLING, "an array in the frame, the control"),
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


def call_problems(row: FrameRow, name: str, code) -> list[str]:
    """Return the problems of the calls of one function against a leaf row or a calling row (the rows).

    Complexity: linear in the instructions of the function.
    """
    instructions = [item for part in code.parts() for item in part.instructions]
    calls = [item.shown for item in instructions if item.mnemonic.startswith("call")]
    if row.frame == LEAF:
        return [f"{name}, {row.claim}, is no leaf: {item}" for item in calls]
    if calls:
        return []
    return [f"{name}, {row.claim}, makes no call, so the control does not hold"]


def register_operand(instruction, position: int) -> str | None:
    """Return the name of the register at an operand position of an instruction, or None for another operand."""
    from assay.readers import objdump

    if position >= len(instruction.operands):
        return None
    operand = instruction.operands[position]
    return operand.name if isinstance(operand, objdump.Register) else None


def is_frame_store(instruction) -> bool:
    """Say if an instruction is a mov whose destination is an address of the frame."""
    from assay.readers import objdump

    if instruction.mnemonic != "mov" or not instruction.operands:
        return False
    target = instruction.operands[0]
    return isinstance(target, objdump.Memory) and target.base in FRAME_REGISTERS and target.index is None


def saves_of(block: list) -> tuple[list[str], list[str]]:
    """Return the saves of a block by a push, and its saves by a mov (the saves).

    The reader gives the operands in the Intel order, so the destination is the first operand.
    Complexity: linear in the instructions of the block.
    """
    pushed: list[str] = []
    moved: list[str] = []
    written: set[str] = set()
    for item in block:
        if item.mnemonic == "push" and register_operand(item, 0) in CALLEE_SAVED:
            pushed.append(item.shown)
        source = register_operand(item, 1)
        if is_frame_store(item) and source in SAVED_BY_MOVE and source not in written:
            moved.append(item.shown)
        target = register_operand(item, 0)
        if target in WHOLE_REGISTER and item.mnemonic not in READERS:
            written.add(WHOLE_REGISTER[target])
    return pushed, moved


def frame_problems(row: FrameRow, name: str, block: list) -> list[str]:
    """Return the problems of the entry block of one function against its row (the rows)."""
    pushed, moved = saves_of(block)
    aligns = [item.shown for item in block if item.mnemonic == "and" and register_operand(item, 0) == STACK_POINTER]
    if row.frame == MOVED:
        if moved:
            return []
        return [f"{name}, {row.claim}, saves no register by a mov in its entry block, so its row does not hold"]
    if row.frame == HEAVY:
        if pushed or moved or aligns:
            return []
        problem = f"{name}, {row.claim}, saves no register and does not realign the stack in its entry block"
        return [f"{problem}, so the control does not hold"]
    saves = pushed + moved
    if row.frame == FEW and len(saves) <= MOST_SAVES:
        saves = []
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
            if row.frame in (LEAF, CALLING):
                problems += call_problems(row, name, codes[name])
            else:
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
    try:
        problems = check_rows(build)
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

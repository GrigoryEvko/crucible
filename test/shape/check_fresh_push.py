"""Compile the probes of a push of a fresh item, and check that no load of the item is wider than its stores.

usage: check_fresh_push.py BUILD_DIR SOURCE_ROOT

Probe
    test/shape/fresh_push.cpp holds two pushes and one control.  Each push builds an item of 32 bytes in its frame,
    with one store for each member, and gives it to an SpscRing at once.  The members have 8 bytes in one item and 4 in
    the other one.

Compile
    The probe compiles with its own command of the compile database of the build (source_codes of check_frames.py).
    The check refuses a build at a level below -O2, so test/shape/CMakeLists.txt registers it only in a release build.

Wide load
    A core forwards a load from its store queue only when one store holds each byte of the load.  So a load of the frame
    that reaches past one of the stores under it waits until those stores leave the queue.  The check reads each store
    and each load with an address in the frame: a base register of FRAME_REGISTERS, no index and a displacement.  A load
    is wide when a store of the function covers a part of its bytes and no store covers all of them.

Verdict
    No push may hold a wide load.  Each push must hold at least MEMBER_STORES stores of its frame, so an item that never
    reached the frame proves nothing.  The control store_wide_item must hold a wide load, which shows that the check
    sees one.  Exit 0 when all hold.  Exit 1 when one does not hold, the probe does not compile or the build is below
    -O2, and 2 on a usage error.  Complexity: one compile, one disassembly, and the product of the loads and the stores
    of each function.
"""

from __future__ import annotations

import argparse
import sys
from dataclasses import dataclass
from pathlib import Path

PROBE_UNIT = "test/shape/fresh_push.cpp"
CONTROL = "store_wide_item"
# The least count of the stores of the members of each push.
MEMBER_STORES = {
    "push_words_into_cells": 4,
    "push_halves_into_cells": 8,
}
FRAME_REGISTERS = ("rsp", "rbp")
WIDTHS = {"BYTE": 1, "WORD": 2, "DWORD": 4, "QWORD": 8, "XMMWORD": 16, "YMMWORD": 32, "ZMMWORD": 64}


@dataclass(frozen=True, slots=True)
class FrameAccess:
    """One load or one store of the frame: its base register, its first byte, its width and its instruction."""

    base: str
    first: int
    width: int
    shown: str

    @property
    def end(self) -> int:
        """Return the byte after the last one."""
        return self.first + self.width

    def covers(self, other: FrameAccess) -> bool:
        """True when this access holds each byte of the other one."""
        return self.base == other.base and self.first <= other.first and other.end <= self.end

    def meets(self, other: FrameAccess) -> bool:
        """True when the two accesses share a byte."""
        return self.base == other.base and self.first < other.end and other.first < self.end


def frame_accesses(code) -> tuple[list[FrameAccess], list[FrameAccess]]:
    """Return the stores and the loads of the frame of a function, in each of its parts.

    The reader gives the operands in the Intel order, so a mov whose first operand is in memory is a store, and one with
    a later operand in memory is a load.  A push and a pop of a register name no operand in memory.
    """
    from assay.guard.engines.elf import codegen_shapes as shapes
    from assay.readers import objdump

    stores: list[FrameAccess] = []
    loads: list[FrameAccess] = []
    for part in shapes.flow_of(code).parts:
        for instruction in part:
            if instruction.mnemonic.startswith(("lea", "nop", "prefetch")):
                continue
            for index, operand in enumerate(instruction.operands):
                if not isinstance(operand, objdump.Memory) or operand.base not in FRAME_REGISTERS:
                    continue
                if operand.index is not None or operand.size not in WIDTHS:
                    continue
                access = FrameAccess(operand.base, operand.displacement or 0, WIDTHS[operand.size], instruction.shown)
                is_store = index == 0 and "mov" in instruction.mnemonic
                (stores if is_store else loads).append(access)
    return stores, loads


def wide_loads(code) -> list[str]:
    """Return each load of the frame that some store holds in part and no store holds in full (the wide load)."""
    stores, loads = frame_accesses(code)
    return [
        load.shown
        for load in loads
        if any(store.meets(load) for store in stores) and not any(store.covers(load) for store in stores)
    ]


def code_of(codes: dict, part: str):
    """Return the code of the one function of the object whose name holds part, or None."""
    names = [name for name in codes if part in name]
    return codes[names[0]] if len(names) == 1 else None


def verdict(codes: dict) -> list[str]:
    """Return the problems of the pushes and of the control (the verdict)."""
    problems: list[str] = []
    for name, least in MEMBER_STORES.items():
        code = code_of(codes, name)
        if code is None:
            problems.append(f"the object of {PROBE_UNIT} holds no single function named {name}")
            continue
        stores, _ = frame_accesses(code)
        if len(stores) < least:
            problems.append(f"{name} holds {len(stores)} stores of its frame, and the item has {least} members")
        problems += [f"{name}: a load waits for the stores of the item: {shown}" for shown in wide_loads(code)]
    control = code_of(codes, CONTROL)
    if control is None or not wide_loads(control):
        problems.append(f"{CONTROL} holds no wide load, so the control does not show that the check sees one")
    return problems


def main(arguments: list[str]) -> int:
    """Compile the probe, read its functions, and print the verdict."""
    parser = argparse.ArgumentParser(prog="check_fresh_push.py")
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
        print(f"check_fresh_push: {problem}")
        return 1
    for problem in problems:
        print(f"check_fresh_push: {problem}")
    if problems:
        return 1
    print(f"check_fresh_push: {len(MEMBER_STORES)} pushes hold no wide load, and the control {CONTROL} holds one.")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

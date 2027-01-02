#!/usr/bin/env python3
"""The plan of a region keeps each tensor alive until an op that can read it, also when the record of the op hides it.

An entry holds the records of at most 4,096 inputs, and some arguments hold a
tensor that no record names.  The op then tells in its tail that a tensor has
no record (TailRole::LEFT_OUT of crucible/ScalarTail.h), or the vessel refuses
the op and the Vigil gets the opaque op in its place.  The plan of the region
then keeps each tensor that was made before the op alive until the op.

Each loop makes some tensors, reads them in one op, and uses the result.  The
checks:

    few tensors      aten::cat of 20 tensors has a record for each one, and
                     each tensor lives until it
    wide op          aten::cat of 40 tensors has a record for each one too
                     (test_wide_ops.py holds the records of such ops)
    many tensors     aten::cat of 4,104 tensors has no record for the last 8
    list of lists    crucible_hidden::take_groups takes a Tensor[][], which no
                     record path reads
    storage          aten::set_ takes the storage of a tensor of the program.
                     Its result is that storage, so its slot is external
    python mode      the two loops of 4,104 tensors and of a list of lists under
                     CrucibleMode, whose C entry reads the same marks
    refused op       aten::to_sparse under CrucibleMode.  The C entry refuses
                     the record of a sparse tensor, and the region holds the
                     opaque op in its place

Usage:
    python test_hidden_tensors.py

Exit 0 when each check passes, 1 otherwise.
"""

from __future__ import annotations

import sys
import tempfile
from collections.abc import Callable
from pathlib import Path

# A caller starts this file by its path, so the vessel directory is not always
# on the import path.
sys.path.insert(0, str(Path(__file__).resolve().parent))

import torch  # noqa: E402

# The import sets one intra-op thread and one inter-op thread.
from test_opaque_op import MAX_ITERATIONS, OPAQUE_OP_SCHEMA  # noqa: E402
from test_record_coverage import read_trace  # noqa: E402

from crucible_mode import CrucibleMode  # noqa: E402
from crucible_native import CrucibleNative, RegionSlot  # noqa: E402

# The elements of each made tensor.  The result of the reader has another count.
ELEMENTS = 48
MADE_BYTES = 4 * ELEMENTS
FEW, WIDE, MANY = 20, 40, 4104


def take_groups(source: torch.Tensor, groups: list[list[torch.Tensor]]) -> torch.Tensor:
    """The CPU kernel of crucible_hidden::take_groups: one element for each list, with no recorded read of a tensor."""
    del source
    return torch.zeros(len(groups))


# The library lives for the process.
LIBRARY = torch.library.Library("crucible_hidden", "DEF")
LIBRARY.define("take_groups(Tensor source, Tensor[][] groups) -> Tensor")
LIBRARY.impl("take_groups", take_groups, "CPU")

SOURCE = torch.arange(float(ELEMENTS))
FACTOR = torch.full((ELEMENTS,), 1.5)
# One row for each made tensor.  Each row has an offset of its own, so the ops
# that make the tensors differ, and no part of a loop repeats.
ROWS = torch.arange(float(MANY * ELEMENTS)).reshape(MANY, ELEMENTS).unbind()


def make(count: int) -> list[torch.Tensor]:
    """Return count new tensors, each one the result of one op."""
    return [torch.mul(row, FACTOR) for row in ROWS[:count]]


def join_few() -> None:
    """Join FEW tensors."""
    torch.relu(torch.cat(make(FEW)))


def join_wide() -> None:
    """Join WIDE tensors."""
    torch.relu(torch.cat(make(WIDE)))


def join_many() -> None:
    """Join MANY tensors."""
    torch.relu(torch.cat(make(MANY)))


def group() -> None:
    """Give four tensors in two lists to one op."""
    made = make(4)
    torch.relu(torch.ops.crucible_hidden.take_groups(SOURCE, [made[:2], made[2:]]))


def alias() -> None:
    """Make a tensor on the storage of a tensor of the program, and read it."""
    view = torch.empty(0)
    view.set_(FACTOR.untyped_storage(), 0, (ELEMENTS,), (1,))
    torch.sum(view)


def run_until_active(body: Callable[[], None], session) -> bool:
    """Run body until the session has an active region, and return False when it gets none."""
    for _ in range(MAX_ITERATIONS):
        body()
        session.flush()
        if session.active_num_ops() > 0:
            return True
    return False


def slots_of(body: Callable[[], None], is_mode: bool) -> list[RegionSlot]:
    """Return the slots of the region of a loop of body, or no slot when the loop gets no region."""
    with (CrucibleMode() if is_mode else CrucibleNative()) as session, torch.no_grad():
        if not run_until_active(body, session):
            return []
        if is_mode:
            return session._vessel.active_region_slots(session._handle)
        return session.active_region_slots()


def judge_lives(label: str, slots: list[RegionSlot], count: int) -> list[str]:
    """Return a problem when a made tensor dies before the op that makes the first result of another size."""
    made = [slot for slot in slots if not slot.is_external and slot.nbytes == MADE_BYTES]
    if len(made) != count:
        return [f"{label}: the region has {len(made)} made tensors in {len(slots)} slots, not {count}"]
    # Each made tensor is the result of one op, and the reader comes after the last one.
    reader = max(slot.birth_op for slot in made) + 1
    early = [slot.slot_id for slot in made if slot.death_op < reader]
    return [f"{label}: {len(early)} of {count} tensors die before the op {reader} that can read them"] if early else []


def judge_alias() -> list[str]:
    """Return a problem when the result of set_ on a storage of the program takes bytes of the pool."""
    slots = [slot for slot in slots_of(alias, is_mode=False) if slot.nbytes == MADE_BYTES]
    if not slots:
        return ["storage: the region has no slot of the size of the storage"]
    planned = [slot.slot_id for slot in slots if not slot.is_external]
    return [f"storage: the plan gives bytes of the pool to the slots {planned} of a storage that the program holds"] \
        if planned else []


def judge_refused() -> list[str]:
    """Return a problem when the region of a loop with a refused op under CrucibleMode holds no opaque op."""
    def body() -> None:
        """Make a sparse tensor of a new tensor, and run one op after it."""
        torch.mul(SOURCE, FACTOR).to_sparse()
        torch.add(SOURCE, FACTOR)

    with tempfile.TemporaryDirectory() as temporary, CrucibleMode() as mode, torch.no_grad():
        path = Path(temporary) / "refused.crtrace"
        if not run_until_active(body, mode) or not mode.export_trace(path):
            return [f"refused op: the loop has no region after {MAX_ITERATIONS} iterations"]
        ops = read_trace(path)
    hidden = sum(op.schema_hash == OPAQUE_OP_SCHEMA for op in ops)
    return [] if hidden else [f"refused op: the region of {len(ops)} ops holds no opaque op"]


def main() -> int:
    """Run each check, and return 0 when no check has a problem."""
    problems = judge_lives("few tensors", slots_of(join_few, is_mode=False), FEW)
    problems += judge_lives("wide op", slots_of(join_wide, is_mode=False), WIDE)
    problems += judge_lives("many tensors", slots_of(join_many, is_mode=False), MANY)
    problems += judge_lives("list of lists", slots_of(group, is_mode=False), 4)
    problems += judge_alias()
    problems += judge_lives("many tensors in the python mode", slots_of(join_many, is_mode=True), MANY)
    problems += judge_lives("list of lists in the python mode", slots_of(group, is_mode=True), 4)
    problems += judge_refused()
    for problem in problems:
        print(f"  FAIL: {problem}")
    if problems:
        return 1
    print("test_hidden_tensors: each of the 8 checks passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())

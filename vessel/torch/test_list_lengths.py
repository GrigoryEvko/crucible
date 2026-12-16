#!/usr/bin/env python3
"""Two calls of one op that split the same scalar slots into its lists in two ways are two ops.

The record flattens each list argument into one slot for each element, with
no length.  So crucible_lists::two(x, [2, 3], [3, 1]) and
crucible_lists::two(x, [2], [3, 3, 1]) give the same slots [2, 3, 3, 1].  The
guard word folds the length of each list (ListShape of entry_slots.h), so the
two calls give two guard words.  The operator is outside the table of
aten_op_table.h, so the boxed fallback records it.  test_mode_entries.py holds
the parity of the guard word of the three record paths for an op of two lists.

    records    a loop of each split gives its own op record: the guard words
               differ, so the content hashes of the two regions differ too
    diverges   a session replays the region of the first split, and one call
               of the second split diverges from it

Usage:
    python test_list_lengths.py

Exit 0 when each check passes, 1 otherwise.
"""

from __future__ import annotations

import sys
import tempfile
from pathlib import Path

# A caller starts this file by its path, so the vessel directory is not always
# on the import path.
sys.path.insert(0, str(Path(__file__).resolve().parent))

import torch  # noqa: E402

# The import sets one intra-op thread and one inter-op thread.  PyTorch refuses
# a second set of the inter-op threads, so this file does not set them again.
from test_record_coverage import TraceOp, record, schema_hash  # noqa: E402

from crucible_native import CrucibleNative  # noqa: E402

# The name of the operator of two lists.
NAME = "crucible_lists::two"

# The most iterations of a loop before its region must replay.
MAX_ITERATIONS = 64


def copy_of(source: torch.Tensor, first: list[int], second: list[int]) -> torch.Tensor:
    """The CPU kernel of crucible_lists::two: a copy of the source, which reads no list."""
    del first, second
    return source.clone()


# The library lives for the process.
LIBRARY = torch.library.Library("crucible_lists", "FRAGMENT")
LIBRARY.define("two(Tensor source, int[] first, int[] second) -> Tensor")
LIBRARY.impl("two", copy_of, "CPU")

SOURCE = torch.ones(4)


def split_step(first: list[int], second: list[int]):
    """Return one iteration of crucible_lists::two with the two lists."""

    def step() -> None:
        torch.ops.crucible_lists.two.default(SOURCE, first, second)

    return step


def first_op(ops: list[TraceOp]) -> TraceOp:
    """Return the first op of crucible_lists::two in a region."""
    wanted = schema_hash(NAME)
    for op in ops:
        if op.schema_hash == wanted:
            return op
    raise RuntimeError(f"the region holds no {NAME}")


def check_records(directory: Path) -> list[str]:
    """Return one line for each problem of the two records of the two splits."""
    first = first_op(record(split_step([2, 3], [3, 1]), directory, "first"))
    second = first_op(record(split_step([2], [3, 3, 1]), directory, "second"))
    problems = []
    if first.scalars != second.scalars:
        problems.append(f"the two splits give the slots {first.scalars} and {second.scalars}, not one set of slots")
    if first.record == second.record:
        problems.append("the two splits give one op record, so a region cannot tell them apart")
    return problems


def check_divergence() -> list[str]:
    """Return one line for each problem of a call of the second split while the first split replays."""
    first = split_step([2, 3], [3, 1])
    second = split_step([2], [3, 3, 1])
    with CrucibleNative() as ctx:
        for _ in range(MAX_ITERATIONS):
            first()
            ctx.flush()
            if ctx.is_compiled():
                break
        if not ctx.is_compiled():
            return [f"the loop of the first split did not replay after {MAX_ITERATIONS} iterations"]
        first()
        before = ctx.status().diverged_count
        second()
        after = ctx.status().diverged_count
    if after != before + 1:
        return [f"the call of the second split gave {after - before} divergences, not one"]
    return []


def main() -> int:
    """Run each check and report."""
    with tempfile.TemporaryDirectory(prefix="crucible-list-lengths-") as scratch:
        problems = check_records(Path(scratch))
    problems += check_divergence()
    for line in problems:
        print(f"  FAIL: {line}")
    if problems:
        return 1
    print("test_list_lengths: each check passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())

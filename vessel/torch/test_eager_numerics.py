#!/usr/bin/env python3
"""A change of the floating-point mode of the host in a replay is a divergence, and the next region has a new hash.

The Vigil records each region under the eager word of PyTorch: the precision of
a float32 matmul, the two TF32 bits, the flush of denormal floats and the
direction of the rounding.  The vessel reads the word at the attach and again at
each region entry.  A changed word stops the replay of the region of the old
word, counts one divergence, and the Vigil records the next region under the new
word.  The check runs a loop of aten::add.Tensor under CrucibleNative one time
for torch.set_flush_denormal and one time for fesetround of the C library:

    replay      the loop replays a region of the attach word
    divergence  a change of the mode between two iterations gives one divergence
    new region  the loop replays again, and the region has a new content hash

Usage:
    python test_eager_numerics.py

Exit 0 when each check passes, 1 otherwise.
"""

from __future__ import annotations

import ctypes
import platform
import sys
from collections.abc import Callable
from pathlib import Path

# A caller starts this file by its path, so the vessel directory is not always
# on the import path.
sys.path.insert(0, str(Path(__file__).resolve().parent))

import torch  # noqa: E402
from crucible_native import CrucibleNative  # noqa: E402

# One intra-op thread and one inter-op thread.  The instruction count of the
# test is then the same in each run, and the budgets of the test launcher hold.
torch.set_num_threads(1)
torch.set_num_interop_threads(1)

# The most iterations of the loop before its region must replay.
MAX_ITERATIONS = 2_000

# The values of <fenv.h>: FE_TONEAREST is 0 on each target of the tree.
FE_TONEAREST = 0
FE_UPWARD = {"x86_64": 0x800, "aarch64": 0x400000}


def set_rounding(direction: int) -> bool:
    """Set the direction of the rounding of the calling thread with fesetround, and give True when it did."""
    return ctypes.CDLL("libm.so.6").fesetround(direction) == 0


def pump_until_replaying(ctx: CrucibleNative, step: Callable[[], None], other_than: int | None = None) -> bool:
    """Run step until the Vigil replays a region whose content hash is not other_than, and give True when it does."""
    for _ in range(MAX_ITERATIONS):
        step()
        if ctx.is_compiled() and ctx.active_content_hash() != other_than:
            return True
        ctx.flush()
    return False


def check_change(name: str, change: Callable[[], bool], restore: Callable[[], object]) -> list[str]:
    """Give one line for each problem of a change of the mode of the host in a replay.

    Args:
        name: The name of the change, for the lines
        change: Changes the mode of the calling thread, and gives False when the host cannot do it
        restore: Gives the mode of before back
    """
    first = torch.ones(4)
    second = torch.ones(4)

    def step() -> None:
        """Run the one op of the loop."""
        torch.add(first, second)

    with CrucibleNative() as ctx:
        if not pump_until_replaying(ctx, step):
            return [f"{name}: replay: the loop does not replay after {MAX_ITERATIONS} iterations"]
        attach_hash = ctx.active_content_hash()
        diverged = ctx.diverged_count()
        region_ops = ctx.active_num_ops()
        if not change():
            return [f"{name}: divergence: the host refuses the change, so the check cannot run"]
        try:
            # The vessel reads the word at the next region entry, which comes
            # at most one iteration of the region later.
            for _ in range(region_ops + 1):
                step()
            problems = []
            if ctx.diverged_count() != diverged + 1:
                problems.append(
                    f"{name}: divergence: the change gives {ctx.diverged_count() - diverged} divergences, not one"
                )
            if not pump_until_replaying(ctx, step, other_than=attach_hash):
                problems.append(
                    f"{name}: new region: no region of the new word replays after {MAX_ITERATIONS} iterations"
                )
            return problems
        finally:
            restore()


def main() -> int:
    """Run each check and report."""
    torch.set_flush_denormal(False)
    problems = check_change("flush", lambda: torch.set_flush_denormal(True), lambda: torch.set_flush_denormal(False))
    problems += check_change(
        "rounding", lambda: set_rounding(FE_UPWARD[platform.machine()]), lambda: set_rounding(FE_TONEAREST)
    )
    for line in problems:
        print(f"  FAIL: {line}")
    if problems:
        return 1
    print("test_eager_numerics: each check passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())

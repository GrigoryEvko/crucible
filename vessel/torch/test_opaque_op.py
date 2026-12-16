#!/usr/bin/env python3
"""A loop with an operation that PyTorch computes and Crucible does not gets a region with the opaque op.

The Vigil takes the operations in post-order: each operation comes after the
operations that it runs.  An operation that raises, or whose record the vessel
refuses, does not reach the Vigil.  Its nest gives the opaque op in its place
(Vigil::give_opaque_op), so a reader of the stream gives the operations of the
nest to it and not to the next operation.  The region holds the opaque op, the
plan keeps each tensor born before it alive until it, and the replay matches
it as each operation.  The check records six loops under CrucibleNative:

    raised nest     aten::linear with a weight of the wrong shape runs
                    aten::t, and then the aten::addmm that it runs raises.  A
                    region builds, holds the opaque op, and replays with no
                    divergence
    raised list op  aten::cat of two tensors whose shapes do not fit raises
                    in its kernel.  aten::cat takes a list, so its records go
                    into a frame of the record stack of the Vigil, and the
                    raise unwinds through the frame and the nest.  The loop
                    then records aten::cat of two tensors that fit, and
                    aten::mul on its result.  A region builds, holds the
                    opaque op, and replays with no divergence
    finished nest   the same loop with a weight of the right shape.  A region
                    builds and holds no opaque op
    raised leaf     crucible_raise::fail raises in its kernel and runs no
                    operation.  A region builds and holds the opaque op
    complex scalar  a real tensor times the Python number 1+2j.  The vessel
                    refuses the complex wrapped number of aten::mul after its
                    nest recorded.  A region builds, holds the opaque op, and
                    replays with no divergence
    warm-up         200 refused calls of crucible_raise::fail in a row, then a
                    real loop.  The run of opaque ops gives no iteration and no
                    region, and the region of the loop holds no opaque op

Usage:
    python test_opaque_op.py

Exit 0 when each check passes, 1 otherwise.
"""

from __future__ import annotations

import sys
import tempfile
from collections.abc import Callable
from dataclasses import dataclass
from pathlib import Path

# A caller starts this file by its path, so the vessel directory is not always
# on the import path.
sys.path.insert(0, str(Path(__file__).resolve().parent))

import torch  # noqa: E402
from crucible_native import CrucibleNative  # noqa: E402

# The import sets one intra-op thread and one inter-op thread, so the
# instruction count of the test is the same in each run.
from test_record_coverage import read_trace  # noqa: E402

# The iteration limit of one loop.  The Vigil activates a region after two
# periods of a loop.
MAX_ITERATIONS = 64

# The iterations of a loop after its activation, which the replay must match.
REPLAYED_ITERATIONS = 4

# The schema hash of the opaque op (kOpaqueOpSchema of crucible/Types.h).
OPAQUE_OP_SCHEMA = 0xB984E8AE07060156

LINEAR_INPUT = (2, 3)
# A weight that aten::linear can multiply, and one that it cannot.
GOOD_WEIGHT = (4, 3)
BAD_WEIGHT = (4, 5)
SCALE_SOURCE = (5,)
COMPLEX_FACTOR = 1 + 2j
# Two pieces that aten::cat joins along dimension 0, and one whose second
# dimension does not fit them.
CAT_PIECE = (2, 3)
CAT_MISFIT = (2, 4)

# The refused calls in a row of the warm-up, and the shape of the loop after it.
WARM_UP_CALLS = 200
LOOP_ROWS = 16
LOOP_WIDTH = 64


@torch.library.custom_op("crucible_raise::fail", mutates_args=())
def fail(source: torch.Tensor) -> torch.Tensor:
    """Raise on each call, before any operation runs."""
    raise RuntimeError("crucible_raise::fail raises on each call")


@dataclass(frozen=True)
class LoopRegion:
    """What a loop under CrucibleNative gets: its region and the replay after it."""

    num_ops: int
    opaque_ops: int
    diverged: int
    is_compiled: bool


def call_and_ignore_raise(call: Callable[[], object]) -> None:
    """Run call, and ignore the RuntimeError that it raises."""
    try:
        call()
    except RuntimeError:
        pass


def record_loop(body: Callable[[], None], directory: Path, label: str) -> LoopRegion:
    """Run body in a loop under CrucibleNative until a region is active, replay it, and return what it got.

    A loop with no region after MAX_ITERATIONS iterations gets a region of 0 ops.
    """
    path = directory / f"{label}.crtrace"
    with CrucibleNative() as ctx:
        for _ in range(MAX_ITERATIONS):
            body()
            if ctx.active_num_ops() > 0:
                break
            # The pipeline processes each recorded iteration before the next
            # one starts, so the result does not depend on its speed.
            ctx.flush()
        num_ops = ctx.active_num_ops()
        if num_ops == 0 or not ctx.export_trace(str(path)):
            return LoopRegion(num_ops=0, opaque_ops=0, diverged=ctx.diverged_count(), is_compiled=False)
        for _ in range(REPLAYED_ITERATIONS):
            body()
        opaque_ops = sum(1 for op in read_trace(path) if op.schema_hash == OPAQUE_OP_SCHEMA)
        return LoopRegion(num_ops=num_ops, opaque_ops=opaque_ops, diverged=ctx.diverged_count(),
                          is_compiled=ctx.is_compiled())


def check_warm_up(source: torch.Tensor, problems: list[str]) -> None:
    """Run WARM_UP_CALLS refused calls in a row, then a real loop, and add a problem for each fault.

    Each refused call gives one opaque op of one key, so the run is a run of one
    key.  The detector accepts no period of opaque ops alone, so the run gives no
    iteration and no region, and the real loop gets a region with no opaque op.
    """
    weight = torch.ones(LOOP_WIDTH, LOOP_WIDTH)
    hidden = torch.ones(LOOP_ROWS, LOOP_WIDTH)
    with tempfile.TemporaryDirectory() as temporary, CrucibleNative() as ctx:
        for _ in range(WARM_UP_CALLS):
            call_and_ignore_raise(lambda: torch.ops.crucible_raise.fail(source))
        ctx.flush()
        if ctx.bg_iterations() != 0 or ctx.active_num_ops() != 0:
            problems.append(f"a warm-up of {WARM_UP_CALLS} refused calls gives {ctx.bg_iterations()} iteration(s) "
                            f"and a region of {ctx.active_num_ops()} op(s)")
        for _ in range(MAX_ITERATIONS):
            torch.relu(hidden @ weight).sum()
            ctx.flush()
            if ctx.active_num_ops() > 0:
                break
        path = Path(temporary) / "warm-up.crtrace"
        if ctx.active_num_ops() == 0 or not ctx.export_trace(str(path)):
            problems.append(f"the loop after the warm-up has no region after {MAX_ITERATIONS} iterations")
            return
        opaque_ops = sum(1 for op in read_trace(path) if op.schema_hash == OPAQUE_OP_SCHEMA)
        if opaque_ops != 0:
            problems.append(f"the region of the loop after the warm-up holds {opaque_ops} opaque op(s)")


def check_replayed(label: str, region: LoopRegion, problems: list[str]) -> None:
    """Add a problem when the loop has no region, or when its replay diverged or left the compiled mode."""
    if region.num_ops == 0:
        problems.append(f"the loop of {label} has no region after {MAX_ITERATIONS} iterations")
        return
    if region.diverged != 0 or not region.is_compiled:
        problems.append(f"the replay of the loop of {label} diverged {region.diverged} time(s), "
                        f"compiled {region.is_compiled}")


def main() -> int:
    """Record the five loops, and report."""
    linear_input = torch.ones(LINEAR_INPUT)
    good_weight = torch.ones(GOOD_WEIGHT)
    bad_weight = torch.ones(BAD_WEIGHT)
    source = torch.ones(SCALE_SOURCE)
    real_source = torch.arange(6.0)

    def raised_nest() -> None:
        call_and_ignore_raise(lambda: torch.nn.functional.linear(linear_input, bad_weight))
        source.mul(2)

    def finished_nest() -> None:
        torch.nn.functional.linear(linear_input, good_weight)
        source.mul(2)

    def raised_leaf() -> None:
        call_and_ignore_raise(lambda: torch.ops.crucible_raise.fail(source))
        source.mul(2)

    def complex_scalar() -> None:
        torch.relu(torch.mul(real_source, COMPLEX_FACTOR).real)

    cat_piece = torch.ones(CAT_PIECE)
    cat_misfit = torch.ones(CAT_MISFIT)

    def raised_list() -> None:
        call_and_ignore_raise(lambda: torch.cat([cat_piece, cat_misfit]))
        torch.cat([cat_piece, cat_piece]).mul(2)

    problems: list[str] = []
    with tempfile.TemporaryDirectory() as temporary:
        directory = Path(temporary)
        raised = record_loop(raised_nest, directory, "raised-nest")
        finished = record_loop(finished_nest, directory, "finished-nest")
        leaf = record_loop(raised_leaf, directory, "raised-leaf")
        complex_loop = record_loop(complex_scalar, directory, "complex-scalar")
        listed = record_loop(raised_list, directory, "raised-list")

    check_replayed("a raised aten::linear", raised, problems)
    check_replayed("a finished aten::linear", finished, problems)
    check_replayed("a raised leaf op", leaf, problems)
    check_replayed("a complex wrapped number", complex_loop, problems)
    check_replayed("a raised aten::cat", listed, problems)
    for label, region in (("a raised aten::linear", raised), ("a raised leaf op", leaf),
                          ("a complex wrapped number", complex_loop), ("a raised aten::cat", listed)):
        if region.num_ops != 0 and region.opaque_ops == 0:
            problems.append(f"the region of the loop of {label} holds no opaque op")
    if finished.opaque_ops != 0:
        problems.append(f"the region of the loop of a finished aten::linear holds {finished.opaque_ops} opaque op(s)")
    check_warm_up(source, problems)

    for line in problems:
        print(f"  FAIL: {line}")
    if problems:
        return 1
    print(f"test_opaque_op: regions of {raised.num_ops}, {finished.num_ops}, {leaf.num_ops}, "
          f"{complex_loop.num_ops} and {listed.num_ops} ops, with {raised.opaque_ops}, 0, {leaf.opaque_ops}, "
          f"{complex_loop.opaque_ops} and {listed.opaque_ops} opaque op(s)")
    return 0


if __name__ == "__main__":
    sys.exit(main())

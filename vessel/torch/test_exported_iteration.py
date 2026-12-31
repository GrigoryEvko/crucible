#!/usr/bin/env python3
"""An exported trace holds one iteration, as the Vigil recorded it.

A region has one name for a loop with gradients off and for the loop with
gradients on, and a replay leaves no record.  So a loop that changes its
gradient mode, or a data scalar, replays the region of before.  The exported
file must then state the recorded iteration whole, and no mix of two iterations.

    switch  the loop records with gradients off and the scale 0.5.  Then it
            replays with gradients on and the scale 0.25.  The export before the
            change and the export after it are the same bytes
    fresh   a session that starts with gradients on and the scale 0.25 states
            these two facts

Usage:
    python test_exported_iteration.py [CASE...]

Exit 0 when each case passes, 1 otherwise.
"""

from __future__ import annotations

import struct
import sys
import tempfile
from pathlib import Path

# A caller starts this file by its path, so the vessel directory is not always
# on the import path.
sys.path.insert(0, str(Path(__file__).resolve().parent))

import torch  # noqa: E402

from case_runner import run_cases  # noqa: E402
from crucible_native import CrucibleNative  # noqa: E402
from test_record_coverage import OP_RECORD, read_schema_names, read_trace  # noqa: E402

SHAPE = (4, 16)
# The iterations of each part of a case.  A new loop replays after fewer iterations.
ITERATIONS = 32
# The place of the gradient flag in the fields of OP_RECORD.
GRADIENT_FIELD = 12
# PyTorch wraps the scale into a tensor, and the record holds its value as a data scalar.
SCALED_OP = "aten::mul.Tensor"


def run_loop(ctx: CrucibleNative, has_gradients: bool, scale: float) -> None:
    """Run the iterations of the loop in a gradient mode, with a data scalar.

    Args:
        ctx: The session that records the loop
        has_gradients: True for a loop with gradients on
        scale: The data scalar of the loop
    """
    with torch.set_grad_enabled(has_gradients):
        for iteration in range(ITERATIONS):
            with ctx.unrecorded():
                source = torch.randn(SHAPE, generator=torch.Generator().manual_seed(iteration))
            torch.relu(source).mul(scale).neg()
            ctx.flush()


def export_facts(ctx: CrucibleNative, path: Path) -> tuple[set[int], set[float]]:
    """Export the region, and give the gradient flags of its ops and the scales of its scaled ops.  O(ops)."""
    if not ctx.export_trace(str(path)):
        raise RuntimeError("the Vigil has no active region")
    names = read_schema_names(path)
    ops = read_trace(path)
    gradients = {OP_RECORD.unpack(op.record)[GRADIENT_FIELD] for op in ops}
    scales = {struct.unpack("<d", struct.pack("<q", op.scalars[0]))[0] for op in ops
              if names.get(op.schema_hash) == SCALED_OP}
    return gradients, scales


def judge_switch() -> list[str]:
    """Record the loop in one mode, replay it in another one, and compare the two exports."""
    problems = []
    with tempfile.TemporaryDirectory() as directory, CrucibleNative() as ctx:
        before, after = Path(directory) / "before.crtrace", Path(directory) / "after.crtrace"
        run_loop(ctx, False, 0.5)
        facts = export_facts(ctx, before)
        if facts != ({0}, {0.5}):
            problems.append(f"the export of the recorded loop states {facts}, not gradients off and the scale 0.5")
        status = ctx.status()
        run_loop(ctx, True, 0.25)
        gained = ctx.status().compiled_iterations - status.compiled_iterations
        if gained == 0 or ctx.status().diverged_count != status.diverged_count:
            problems.append(f"the loop with gradients on replays {gained} iterations of the region, so the case shows "
                            f"nothing")
        export_facts(ctx, after)
        if after.read_bytes() != before.read_bytes():
            problems.append("a replay in another mode changes the export of the recorded iteration")
    return problems


def judge_fresh() -> list[str]:
    """Record the loop with gradients on in a new session, and read its facts."""
    with tempfile.TemporaryDirectory() as directory, CrucibleNative() as ctx:
        run_loop(ctx, True, 0.25)
        facts = export_facts(ctx, Path(directory) / "fresh.crtrace")
    return [] if facts == ({1}, {0.25}) else [f"the export states {facts}, not gradients on and the scale 0.25"]


CASES = {"switch": judge_switch, "fresh": judge_fresh}


def main(names: list[str]) -> int:
    """Run the named cases, or each case (run_cases)."""
    torch.set_num_threads(1)
    return run_cases("test_exported_iteration", CASES, names)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

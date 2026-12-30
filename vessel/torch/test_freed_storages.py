#!/usr/bin/env python3
"""A plan binds no tensor through the address of a storage that the program gave back.

The prepare of a replay finds each tensor of the call by the storage that the
followed forward read.  A forward can read a tensor with no storage, such as a
parameter that the program freed, when the op reads only its shape.  The Vigil
then holds no address for it (CrucibleContext::read_external_data).

    moved   the forward reads one buffer for its shape alone and another one for
            its values.  Both hold ones.  The program frees the first one, and the
            second one gets its old storage.  No plan binds the second one in
            place of the first one.  Each result stays right while the program
            changes one of the two.  With a storage in each buffer, the model
            replays again

Usage:
    python test_freed_storages.py [CASE...]

Exit 0 when each case passes, 1 otherwise.
"""

from __future__ import annotations

import sys
from pathlib import Path

# A caller starts this file by its path, so the vessel directory is not always
# on the import path.
sys.path.insert(0, str(Path(__file__).resolve().parent))

import torch  # noqa: E402
from torch import nn  # noqa: E402

from case_runner import run_cases  # noqa: E402
from crucible_native import CrucibleNative, ReplayOutcome  # noqa: E402

SHAPE = (4, 16)
# The calls of each part of a case.  A new model replays after fewer calls.
CALLS = 24


class TwoBuffers(nn.Module):
    """A model that reads one buffer for its shape and another one for its values."""

    def __init__(self) -> None:
        """Make both buffers of ones."""
        super().__init__()
        self.register_buffer("shape_of", torch.ones(SHAPE))
        self.register_buffer("scale", torch.ones(SHAPE))

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Scale the source, and add ones in the shape of the first buffer."""
        return torch.relu(source).mul(self.scale).add(torch.ones_like(self.shape_of))


def make_freed() -> torch.Tensor:
    """A tensor of ones whose storage the program gave back, so it has its shape and no address."""
    freed = torch.ones(SHAPE)
    freed.untyped_storage().resize_(0)
    return freed


def judge_moved() -> list[str]:
    """Free one buffer, give its storage to the other one, and look for a plan that binds the wrong one."""
    model, problems = TwoBuffers(), []
    draw = torch.Generator().manual_seed(11)
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)

        def count_after_calls(part: str) -> tuple[int, int]:
            """Call the model, judge each result, and give the plans and the replays that the calls gained."""
            plans, replays = ctx.prepare_outcomes[ReplayOutcome.DONE], ctx.replay_outcomes[ReplayOutcome.DONE]
            for _ in range(CALLS):
                source = torch.randn(SHAPE, generator=draw)
                result = model(source)
                with ctx.unrecorded():
                    if not torch.equal(result, TwoBuffers.forward(model, source)):
                        problems.append(f"a call gives a wrong result: {part}")
                ctx.flush()
            return (ctx.prepare_outcomes[ReplayOutcome.DONE] - plans, ctx.replay_outcomes[ReplayOutcome.DONE] - replays)

        if count_after_calls("two buffers with a storage")[1] == 0:
            problems.append("the model with two storages does not replay")
        model.scale, model.shape_of = model.shape_of, make_freed()
        gained = count_after_calls("the first buffer is freed")
        if gained != (0, 0):
            problems.append(f"{gained[0]} plans bind another tensor in place of the freed one, and "
                            f"{gained[1]} calls replay them")
        model.scale.fill_(3.0)
        count_after_calls("the second buffer holds threes")
        model.shape_of = torch.ones(2, *SHAPE)
        if count_after_calls("the first buffer has a storage and one more extent")[1] == 0:
            problems.append("the model does not replay after its buffer got a storage again")
    return problems


CASES = {"moved": judge_moved}


def main(names: list[str]) -> int:
    """Run the named cases, or each case (run_cases)."""
    torch.set_num_threads(1)
    return run_cases("test_freed_storages", CASES, names)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

#!/usr/bin/env python3
"""A replay gives the bits of the eager forward on inputs that differ from the warm-up, or the prepare refuses it.

The first follows of a plan compare a replay with the eager forward on the
inputs of the warm-up.  Inputs of zeros, of ones or of small numbers can give
equal bits for a plan that is wrong.  So each case warms a plan on one input,
then calls the forward on another one, and compares the bits with a forward
outside of a session.  A case states if its forward replays, or the outcome of
the prepare that refuses it.  A refused forward runs eagerly.

    base after view     a forward reads a tensor after it made a view of it,
                        such as relu(x.t()).t() - x, or a transpose with a
                        residual.  Each view of a storage is a value of its
                        own, so a view does not take the place of its base
    view of a view      the same for a slice, a transpose of the slice, and the
                        slice again
    in place            an op that writes a view in place writes the bytes of
                        its base, and an out= argument takes the result
    own argument        contiguous of a contiguous tensor gives its argument
    element type        a view of the bytes as another element type
    changed view        t_ and squeeze_ change the view of their own argument,
                        so the prepare refuses them with ARGUMENT_KIND

Usage:
    python test_replay_values.py

Exit 0 when each check passes, 1 otherwise.
"""

from __future__ import annotations

import contextlib
import sys
from collections.abc import Callable
from pathlib import Path
from typing import Any, NamedTuple

# A caller starts this file by its path, so the vessel directory is not always
# on the import path.
sys.path.insert(0, str(Path(__file__).resolve().parent))

import torch  # noqa: E402
import torch.nn as nn  # noqa: E402

from crucible_native import CrucibleNative, ReplayFollow, ReplayOutcome, same_bits  # noqa: E402

# One intra-op thread and one inter-op thread, so the replay and the eager
# forward run the same kernels in the same order.
torch.set_num_threads(1)
torch.set_num_interop_threads(1)

SEED = 42
# The most iterations of a loop before its region must replay.
MAX_ITERATIONS = 64

# The body of a forward: it takes a linear layer of WIDTH inputs and outputs,
# and the arguments of the forward, and it gives the result of the forward.
WIDTH = 8
Compute = Callable[..., Any]


class Net(nn.Module):
    """A module with one linear layer, whose forward is one function of this file."""

    def __init__(self, compute: Compute) -> None:
        """Keep the function of the forward and make the layer."""
        super().__init__()
        self.compute = compute
        self.lin = nn.Linear(WIDTH, WIDTH)

    def forward(self, *arguments: torch.Tensor) -> Any:
        """Return the result of the function on the layer and the arguments."""
        return self.compute(self.lin, *arguments)


def base_after_view(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Read the source after a transpose of it."""
    return torch.relu(source.t()).t() - source


def square_base_after_view(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Subtract a square source from its transpose, so no size shows a wrong tensor."""
    return torch.relu(source.t()) - source


def transpose_with_residual(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Run the layer on the transpose, and add the source."""
    return lin(source.transpose(1, 2)).transpose(1, 2) + source


def two_views(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Take two columns of one activation."""
    activation = lin(source)
    return activation.select(1, 0) - activation.select(1, 7)


def view_of_view(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Read a slice after a transpose of the slice."""
    part = source[1:]
    return torch.relu(part.t()).t() - part * 2.0


def write_through_view(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Write a half of an activation in place, and read the whole."""
    activation = lin(source)
    activation[:, :4].mul_(3.0)
    return activation + 1.0


def read_view_after_write(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Write an activation in place after a transpose of it, and read the transpose."""
    activation = lin(source)
    turned = activation.t()
    activation.relu_()
    return turned * 2.0


def write_out_argument(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Give the result of an add to the out argument, which is an input too."""
    activation = lin(source)
    torch.add(activation, source, out=activation)
    return activation * 2.0


def give_own_argument(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Read an activation through contiguous, which gives its argument, and through its own name."""
    activation = lin(source)
    return torch.relu(activation.contiguous()) - activation


def read_as_other_type(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Read an activation as numbers and as the integers of its bits."""
    activation = lin(source)
    return torch.relu(activation) - (activation.view(torch.int32) & 1)


def transpose_in_place(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Transpose an activation in place after a view of it."""
    activation = lin(source)
    turned = activation.view(4, WIDTH)
    activation.t_()
    return turned - torch.relu(activation).t()


def squeeze_in_place(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Take a dimension of an activation out in place."""
    activation = lin(source).unsqueeze(0)
    activation.squeeze_(0)
    return torch.relu(activation) - source


def make_random(shape: tuple[int, ...]) -> tuple[torch.Tensor, torch.Tensor]:
    """Return two random inputs."""
    return torch.randn(shape), torch.randn(shape)


def make_zero_warm(shape: tuple[int, ...]) -> tuple[torch.Tensor, torch.Tensor]:
    """Return a warm-up of zeros and a random input."""
    return torch.zeros(shape), torch.randn(shape)


class Case(NamedTuple):
    """One forward and its inputs.

    Attributes:
        compute: The function of the forward
        shape: The shape of the argument
        make_inputs: The input of the warm-up and the input of the judged call
        prepare: The one outcome of the prepares of the warm-up
        outcome: The outcome of the judged call after a prepare with DONE
        around: The context of the judged call
        change: What the case does to the model before the judged call
    """

    compute: Compute
    shape: tuple[int, ...] = (4, WIDTH)
    make_inputs: Callable[[tuple[int, ...]], tuple[torch.Tensor, torch.Tensor]] = make_random
    prepare: ReplayOutcome = ReplayOutcome.DONE
    outcome: ReplayOutcome = ReplayOutcome.DONE
    around: Callable[[], contextlib.AbstractContextManager[Any]] = contextlib.nullcontext
    change: Callable[[Net], None] | None = None


CASES = {
    "base after view": Case(base_after_view),
    "base after view, zeros": Case(square_base_after_view, (WIDTH, WIDTH), make_zero_warm),
    "transpose with a residual": Case(transpose_with_residual, (2, WIDTH, 4)),
    "two views of one activation": Case(two_views),
    "view of a view": Case(view_of_view),
    "in place through a view": Case(write_through_view),
    "read of a view after a write in place": Case(read_view_after_write),
    "out argument": Case(write_out_argument),
    "own argument": Case(give_own_argument),
    "element type": Case(read_as_other_type),
    "transpose in place": Case(transpose_in_place, prepare=ReplayOutcome.ARGUMENT_KIND),
    "squeeze in place": Case(squeeze_in_place, prepare=ReplayOutcome.ARGUMENT_KIND),
}


def judge_case(case: Case) -> list[str]:
    """Warm the forward of a case, call it on another input, and return one line for each problem."""
    torch.manual_seed(SEED)
    model = Net(case.compute).eval()
    warm, live = case.make_inputs(case.shape)
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        for _ in range(MAX_ITERATIONS):
            model(warm)
            ctx.flush()
            if ctx.is_compiled():
                break
        # The verify, which prepares the plan, and the first follows of it.
        for _ in range(1 + ReplayFollow().first):
            model(warm)
        prepares = {outcome for outcome, count in ctx.prepare_outcomes.items() if count}
        if case.change is not None:
            case.change(model)
        before = dict(ctx.replay_outcomes)
        with case.around():
            result = model(live)
        outcomes = {outcome for outcome, count in ctx.replay_outcomes.items() if count != before[outcome]}
        before = dict(ctx.replay_outcomes)
        if case.around is not contextlib.nullcontext:
            model(live)
        replays_after = ctx.replay_outcomes[ReplayOutcome.DONE] - before[ReplayOutcome.DONE]
        divergences = ctx.follow_counts["follow_divergences"]
    with torch.no_grad(), case.around():
        eager = model(live)
    problems = []
    if prepares != {case.prepare}:
        problems.append(f"the prepares give {sorted(outcome.name for outcome in prepares)}, not {case.prepare.name}")
    # A refused region has no plan, so the judged call asks for no replay.
    expected = {case.outcome} if case.prepare == ReplayOutcome.DONE else set()
    if outcomes != expected:
        problems.append(f"the call gives {sorted(outcome.name for outcome in outcomes)}, not "
                        f"{sorted(outcome.name for outcome in expected)}")
    if case.around is not contextlib.nullcontext and replays_after != 1:
        problems.append("the call after the mode does not replay, so the mode dropped the plan")
    if divergences != 0:
        problems.append(f"{divergences} follows diverged")
    if not same_bits(result, eager):
        problems.append("the result differs from the eager forward")
    return problems


def main() -> int:
    """Run each case and report."""
    problems = []
    for name, case in CASES.items():
        try:
            problems += [f"{name}: {line}" for line in judge_case(case)]
        except RuntimeError as error:
            problems.append(f"{name}: a call of the forward raises {error}")
    for line in problems:
        print(f"  FAIL: {line}")
    if problems:
        return 1
    print(f"test_replay_values: each of the {len(CASES)} cases passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())

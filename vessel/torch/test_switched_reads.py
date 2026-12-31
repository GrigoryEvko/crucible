#!/usr/bin/env python3
"""A model that starts to read other tensors gives no wrong result, also when the tensors hold equal values at first.

The guard of an op holds the layout of its tensors, and not which tensors they
are.  So two programs with the same ops match one recorded region, and they can
read their tensors in two ways.  A plan of the wrong way gives the right result
while the tensors hold equal values, so no compare of results finds it.  The
Vigil compares the storages that a forward reads (Vigil::start_output_watch).

    switch     a model replays one way to read, and a flag changes the way.
               Then the program gives the tensors different values.  Each later
               call has the bits of a twin that no session knows, and the second
               way replays too
    alone      a model that has one way from its first call on keeps its
               replays, and no follow of it differs
    shared     two wrapped models share one buffer, and one of them writes into
               it.  Each result of the other one has the bits of its twin
    hidden     a change that no pin sees, right before a sampled follow.  The
               follow finds it, although the tensors hold equal values
"""

from __future__ import annotations

import decimal
import sys
from collections.abc import Callable
from pathlib import Path
from typing import NamedTuple
from unittest import mock

import torch
from torch import nn

sys.path.insert(0, str(Path(__file__).resolve().parent))

import replay_pins
from case_runner import run_cases
from crucible_native import CrucibleNative, ReplayFollow, ReplayOutcome

WIDTH = 8
# The calls before the switch, the calls between the switch and the write, and the compared calls after the write.
WARM_CALLS = 24
SWITCHED_CALLS = 12
CALLS = 200
INPUTS = [torch.randn(4, WIDTH, generator=torch.Generator().manual_seed(900 + call)) for call in range(64)]
Forward = Callable[["Reader", torch.Tensor], torch.Tensor]


class Reads(NamedTuple):
    """Two ways to read, with the same ops in the same order."""

    first: Forward
    second: Forward
    # The tensors are parameters, and not buffers.
    has_parameters: bool = False
    # Each input before the write holds one value, so the two results of aminmax are equal.
    is_constant: bool = False


class Reader(nn.Module):
    """A model with two tensors, low and high, which start equal, and with one of two ways to read them."""

    def __init__(self, reads: Reads, is_second: bool = False) -> None:
        """Make the two tensors, and choose the way."""
        super().__init__()
        self.reads = reads
        self.is_second = is_second
        for name in ("low", "high"):
            values = torch.linspace(0.5, 1.5, WIDTH)
            if reads.has_parameters:
                self.register_parameter(name, nn.Parameter(values, requires_grad=False))
            else:
                self.register_buffer(name, values)

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Read the tensors in the chosen way."""
        return self.reads.second(self, source) if self.is_second else self.reads.first(self, source)


def scale_by_results(source: torch.Tensor, is_swapped: bool) -> torch.Tensor:
    """Read the two results of one op, in their order or in the other one."""
    least, most = torch.aminmax(source, dim=-1, keepdim=True)
    return source.sub(most).mul(least) if is_swapped else source.sub(least).mul(most)


def subtract_products(model: Reader, source: torch.Tensor, is_swapped: bool) -> torch.Tensor:
    """Read the results of two ops of one kind, in their order or in the other one."""
    first, second = source.mul(model.low), source.mul(model.high)
    return second.sub(first) if is_swapped else first.sub(second)


def scale_by_low(model: Reader, source: torch.Tensor) -> torch.Tensor:
    """Read low."""
    return source.mul(model.low)


def scale_by_high(model: Reader, source: torch.Tensor) -> torch.Tensor:
    """Read high."""
    return source.mul(model.high)


def read_low_high(model: Reader, source: torch.Tensor) -> torch.Tensor:
    """Read low and then high."""
    return source.sub(model.low).div(model.high)


def read_high_low(model: Reader, source: torch.Tensor) -> torch.Tensor:
    """Read high and then low."""
    return source.sub(model.high).div(model.low)


def read_low_low(model: Reader, source: torch.Tensor) -> torch.Tensor:
    """Read low two times."""
    return source.sub(model.low).div(model.low)


PROGRAMS: dict[str, Reads] = {
    "one of two buffers": Reads(scale_by_low, scale_by_high),
    "one of two parameters": Reads(scale_by_low, scale_by_high, has_parameters=True),
    "two buffers in the other order": Reads(read_low_high, read_high_low),
    "two parameters in the other order": Reads(read_low_high, read_high_low, has_parameters=True),
    "one buffer, then two": Reads(read_low_low, read_low_high),
    "one parameter, then two": Reads(read_low_low, read_low_high, has_parameters=True),
    "two buffers, then one": Reads(read_low_high, read_low_low),
    "two results of one op in the other order": Reads(lambda _, source: scale_by_results(source, False),
                                                      lambda _, source: scale_by_results(source, True),
                                                      is_constant=True),
    "results of two ops in the other order": Reads(lambda model, source: subtract_products(model, source, False),
                                                   lambda model, source: subtract_products(model, source, True)),
}


def has_same_bits(left: torch.Tensor, right: torch.Tensor) -> bool:
    """True when two tensors of floats have the same shape and the same bits."""
    return left.shape == right.shape and torch.equal(left.view(torch.int32), right.view(torch.int32))


def call_early(ctx: CrucibleNative, model: Reader, calls: int) -> None:
    """Call the model with the inputs before the write, and let the pipeline take each call."""
    constant = torch.ones(4, WIDTH)
    for call in range(calls):
        model(constant if model.reads.is_constant else INPUTS[call % len(INPUTS)])
        ctx.flush()


def count_wrong(model: nn.Module, twin: nn.Module, calls: int = CALLS) -> int:
    """The count of the calls whose result has other bits than the one of the twin."""
    sources = (INPUTS[call % len(INPUTS)] for call in range(calls))
    return sum(not has_same_bits(model(source), twin(source)) for source in sources)


def judge_switch(reads: Reads) -> list[str]:
    """Change the way after some replays, write into low, compare each later call, and count its replays.

    The two ways have two content hashes, so the second way gets a region of
    its own and replays too.
    """
    model, twin = Reader(reads), Reader(reads)
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        call_early(ctx, model, WARM_CALLS)
        early = ctx.replay_outcomes[ReplayOutcome.DONE]
        model.is_second = twin.is_second = True
        call_early(ctx, model, SWITCHED_CALLS)
        for changed in (model, twin):
            changed.low.mul_(3.0)
        replays = ctx.replay_outcomes[ReplayOutcome.DONE]
        wrong = count_wrong(model, twin)
        replays = ctx.replay_outcomes[ReplayOutcome.DONE] - replays
    problems = [] if wrong == 0 else [f"{wrong} of {CALLS} calls give a wrong result"]
    if early == 0:
        problems.append("no call before the switch replays")
    # The first other input and the sampled follow are eager.
    if replays < CALLS - 3:
        problems.append(f"only {replays} of {CALLS} calls after the switch replay")
    return problems


def judge_alone(reads: Reads, is_second: bool) -> list[str]:
    """Run one way from the first call on, and count the replays and the follows that differ."""
    model, twin = Reader(reads, is_second), Reader(reads, is_second)
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        call_early(ctx, model, WARM_CALLS)
        for changed in (model, twin):
            changed.low.mul_(3.0)
        replays = ctx.replay_outcomes[ReplayOutcome.DONE]
        wrong = count_wrong(model, twin)
        replays = ctx.replay_outcomes[ReplayOutcome.DONE] - replays
        diverged = ctx.follow_counts["follow_divergences"] + ctx.diverged_count()
    problems = [] if wrong == 0 else [f"{wrong} of {CALLS} calls give a wrong result"]
    if diverged != 0:
        problems.append(f"{diverged} forwards diverge")
    # The first other input and the sampled follow are eager.
    if replays < CALLS - 3:
        problems.append(f"only {replays} of {CALLS} calls replay")
    return problems


class Writer(nn.Module):
    """A model that adds to a shared buffer in place."""

    def __init__(self, shared: torch.Tensor) -> None:
        """Hold the shared buffer."""
        super().__init__()
        self.register_buffer("shared", shared)

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Write the buffer, and read it."""
        self.shared.add_(0.125)
        return source.mul(self.shared)


def judge_shared() -> list[str]:
    """Let a wrapped model write into the buffer that another wrapped model reads."""
    reads = PROGRAMS["one buffer, then two"]
    model, twin = Reader(reads), Reader(reads)
    writer, writer_twin = Writer(model.low), Writer(twin.low)
    problems = []
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        ctx.enable_region_replay(writer)
        for call in range(CALLS):
            source = INPUTS[call % len(INPUTS)]
            if not has_same_bits(writer(source), writer_twin(source)):
                problems.append("the writer gives a wrong result")
            if not has_same_bits(model(source), twin(source)):
                problems.append("the reader gives a wrong result")
            ctx.flush()
        if ctx.replay_outcomes[ReplayOutcome.DONE] < CALLS // 2:
            problems.append("the reader does not replay")
    return problems


def read_by_context(model: Reader, source: torch.Tensor) -> torch.Tensor:
    """Read low, and then low or high, as a state inside an object of the module decimal says."""
    return source.sub(model.low).div(model.high if decimal.DefaultContext.prec > 40 else model.low)


def judge_hidden() -> list[str]:
    """Change the way by a state that no pin sees, and look for a follow that differs.

    The pins refuse this forward.  So the test makes the gap itself: it tells the
    walk that no object of a library has a state.  The tensors hold equal values,
    so each replay up to the follow gives the right bits, and the results of the
    follow are equal.
    """
    with mock.patch.object(replay_pins, "_is_library_state", lambda value, look=type: False):
        return follow_the_hidden_change()


def follow_the_hidden_change() -> list[str]:
    """Replay the reader of the context, change the context, and tell what the follows found."""
    every = 16
    model = Reader(Reads(read_by_context, read_by_context))
    precision = decimal.DefaultContext.prec
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model, ReplayFollow(every=every))
        call_early(ctx, model, WARM_CALLS)
        replays = ctx.replay_outcomes[ReplayOutcome.DONE]
        early = ctx.follow_counts["follow_divergences"]
        try:
            decimal.DefaultContext.prec = 50
            call_early(ctx, model, 2 * every)
        finally:
            decimal.DefaultContext.prec = precision
        divergences = ctx.follow_counts["follow_divergences"] - early
    if replays == 0 or early != 0:
        return [f"{replays} calls replay before the change, and {early} follows differ"]
    return [] if divergences != 0 else ["no follow finds the other buffer"]


CASES: dict[str, Callable[[], list[str]]] = {
    **{f"switch, {name}": (lambda reads=reads: judge_switch(reads)) for name, reads in PROGRAMS.items()},
    **{f"alone, {name}, {way} way": (lambda reads=reads, is_second=is_second: judge_alone(reads, is_second))
       for name, reads in PROGRAMS.items() for way, is_second in (("first", False), ("second", True))},
    "shared buffer that another model writes": judge_shared,
    "hidden change of the way": judge_hidden,
}


def main(names: list[str]) -> int:
    """Run the named cases, or each case (run_cases)."""
    torch.set_num_threads(1)
    return run_cases("test_switched_reads", CASES, names)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

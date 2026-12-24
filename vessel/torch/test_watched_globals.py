#!/usr/bin/env python3
"""A change of the globals of a forward ends its plan for a name that it reads, and leaves the program as it is.

The replay module watches the globals dict of each code that a forward runs, and
CPython calls the module at each change of it (on_dict_event of
replay_module.cpp).  Each case changes the globals of this file and compares the
next results with those of a twin that no session knows.

    unread     a new value of a name that the forward does not read, as a loop
               of a script gives one in each iteration, keeps the plan
    read       a new value of a name that the forward reads makes the plan
               stale, and the next call gives the result of the new value
    errors     a program in C changes the dict while an error is set.  The error
               comes out as it was, for a plain name and for one whose compare
               with a name of the forward raises an error of its own.  The
               check module of test/vessel_thp_variable_module.cpp is this
               program, from the folder test of the build that CRUCIBLE_BUILD_DIR
               names
"""

from __future__ import annotations

import sys
from collections.abc import Callable
from pathlib import Path

import torch
from torch import nn

sys.path.insert(0, str(Path(__file__).resolve().parent))

from case_runner import run_cases
from crucible_native import CrucibleNative, ReplayOutcome
from test_thp_variable import load_module

WIDTH = 8
WARM_CALLS = 24
INPUTS = [torch.randn(4, WIDTH, generator=torch.Generator().manual_seed(900 + call)) for call in range(WARM_CALLS)]

# The global that the forward reads, and one that it does not read.
SCALE = 2.0
NOISE = 0


class Net(nn.Module):
    """One linear layer, with a global of this file as the scale of its result."""

    def __init__(self, seed: int) -> None:
        """Make the layer from the seed."""
        super().__init__()
        torch.manual_seed(seed)
        self.layer = nn.Linear(WIDTH, WIDTH)

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Run the layer, and scale its result.  float is a name of the builtins, which this file does not hold."""
        return self.layer(source) * float(SCALE)


class RaisingName(str):
    """A name whose compare raises an error while raises is True."""

    __slots__ = ()
    raises = True
    __hash__ = str.__hash__

    def __eq__(self, other: object) -> bool:
        """Raise the error of the compare, or compare the texts."""
        if RaisingName.raises:
            raise RuntimeError("the compare of the name raises")
        return str.__eq__(self, other)


def judge_change(change: Callable[[], None], keeps_plan: bool) -> list[str]:
    """Give a model a plan, change the globals of this file, and look at the plan and at the next results."""
    global SCALE
    model, twin = Net(1), Net(1)
    problems = []
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        for source in INPUTS:
            model(source)
            ctx.flush()
        before, stale = ctx.replay_outcomes[ReplayOutcome.DONE], ctx.replay_counts()["stale_calls"]
        try:
            change()
            if not torch.equal(model(INPUTS[0]), twin(INPUTS[0])):
                problems.append("the call after the change gives a wrong result")
        finally:
            SCALE = 2.0
        if keeps_plan and ctx.replay_outcomes[ReplayOutcome.DONE] != before + 1:
            problems.append("the call after the change does not replay")
        if not keeps_plan and ctx.replay_counts()["stale_calls"] != stale + 1:
            problems.append("the plan is not stale after the change")
    return problems


def change_noise() -> None:
    """Give the name that the forward does not read a new value."""
    global NOISE
    NOISE += 1


def change_scale() -> None:
    """Give the name that the forward reads a new value."""
    global SCALE
    SCALE = 3.0


def judge_error(name: str, keeps_plan: bool) -> list[str]:
    """Change the globals of this file in C while an error is set, and look at the error that comes out."""
    program = ValueError("the error of the program")
    found: list[BaseException | None] = []

    def change() -> None:
        """Put the name into the globals, keep the error that comes out, and take the name away."""
        try:
            load_module().set_item_with_error(globals(), name, 0, program)
            found.append(None)
        except Exception as error:  # noqa: BLE001 - the case judges each error
            found.append(error)
        RaisingName.raises = False
        try:
            del globals()[name]
        finally:
            RaisingName.raises = True

    problems = judge_change(change, keeps_plan)
    if found != [program]:
        problems.append(f"the program gets {found}, not its own error")
    return problems


CASES: dict[str, Callable[[], list[str]]] = {
    "name that the forward does not read": lambda: judge_change(change_noise, keeps_plan=True),
    "name that the forward reads": lambda: judge_change(change_scale, keeps_plan=False),
    "error and a plain name": lambda: judge_error("a_name_of_no_one", keeps_plan=True),
    "error and a name whose compare raises": lambda: judge_error(RaisingName("float"), keeps_plan=False),
}


def main(names: list[str]) -> int:
    """Run the named cases, or each case (run_cases)."""
    torch.set_num_threads(1)
    return run_cases("test_watched_globals", CASES, names)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

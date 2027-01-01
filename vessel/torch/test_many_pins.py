#!/usr/bin/env python3
"""A replay of a model with many layers compares each pinned object, at the first places and at the last ones.

A plan holds the cells, the objects and the operators that its forward read in arrays (PinnedState of replay_module.cpp and
ReplayKernels of crucible_fallback.cpp).  The walk of a long array asks the cache for the next entries first, and the
search of an argument halves the array.  So each case changes one entry and leaves the others, at several places.

    cell        the content of the closure cell of one layer.  CPython gives no event for it
    class       the class of one layer or of one buffer, whose object stays.  It gives no event either.  The plan holds
                its objects in the order of their addresses, so the places of this case are places of that order
    argument    a buffer of the model as its argument.  The forward compares the argument with each buffer by its
                identity, so a replay of the plan for another tensor would give a wrong result
    operator    a kernel that a library of C++ registers for one of the operators of the forward

The call after a change finds the plan stale and gives the result of a twin that no session wraps.

Usage:
    python test_many_pins.py

Exit 0 when each check passes, 1 otherwise.
"""

from __future__ import annotations

import sys
from collections.abc import Callable
from pathlib import Path

# A caller starts this file by its path, so the vessel directory is not always
# on the import path.
sys.path.insert(0, str(Path(__file__).resolve().parent))

import torch  # noqa: E402
import torch.nn as nn  # noqa: E402

from crucible_native import CrucibleNative, ReplayOutcome  # noqa: E402

torch.set_num_threads(1)

# The layers of the model, and its buffers.  Their pins are more than kFewPins of replay_module.cpp, so a replay takes
# the walk that asks the cache for the next entries.
LAYERS = 64
# The places of the changes: the two ends, and each side of the lengths at which that walk changes its way.
PLACES = (0, 1, 15, 16, 31, 32, -17, -16, -2, -1)
# The most calls after a change before the model replays again.
MOST_CALLS = 400
# The operators of the forward, in the order of their first ops.
OPERATORS = ("sin", "cos", "tanh", "neg", "abs", "exp")


def give_value(value: float) -> Callable[[], float]:
    """Return a function that gives a number of its closure."""
    return lambda: value


class Layer(nn.Module):
    """A layer that adds a number, which stands in a closure cell."""

    def __init__(self, value: float) -> None:
        """Make the closure."""
        super().__init__()
        self.value = give_value(value)

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Add the number."""
        return source + self.value()


class DoubledLayer(Layer):
    """A layer that doubles its argument."""

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Double the argument."""
        return source * 2.0


class NamedTensor(torch.Tensor):
    """Another class for a buffer."""


class Net(nn.Module):
    """Many layers, a buffer for each one, and one op of each operator."""

    def __init__(self) -> None:
        """Make the layers and the buffers."""
        super().__init__()
        self.layers = nn.ModuleList(Layer(0.25 * place) for place in range(LAYERS))
        # The walk of the pins meets the buffers from the highest address on, so a plan must sort its objects.
        tables = sorted([torch.empty(4) for _ in range(LAYERS)], key=id, reverse=True)
        for place, table in enumerate(tables):
            self.register_buffer(f"table{place}", table.fill_(0.01 * place))

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Run the layers.  For a buffer of the model as the argument, scale the result."""
        scale = 1.0
        for place, table in enumerate(self._buffers.values()):
            if source is table:
                scale = 2.0 + place
        for layer in self.layers:
            source = layer(source)
        for name in OPERATORS:
            source = getattr(torch, name)(source)
        return source * scale


def wait_for_replay(ctx: CrucibleNative, model: Net) -> bool:
    """Call the model until a call replays, and return whether one did."""
    for _ in range(MOST_CALLS):
        before = ctx.replay_outcomes[ReplayOutcome.DONE]
        model(torch.rand(4))
        ctx.flush()
        if ctx.replay_outcomes[ReplayOutcome.DONE] > before:
            return True
    return False


def judge_call(ctx: CrucibleNative, model: Net, twin: Net, change: Callable[[], None]) -> list[str]:
    """Make a change of a model with a plan, and look that the next call does not replay and gives the result of the twin."""
    problems = [] if wait_for_replay(ctx, model) else ["no call before the change replays"]
    change()
    before, source = ctx.replay_outcomes[ReplayOutcome.DONE], torch.rand(4)
    result = model(source)
    if ctx.replay_outcomes[ReplayOutcome.DONE] != before:
        problems.append("the call after the change replays")
    with ctx.unrecorded():
        if not torch.equal(result, twin(source)):
            problems.append("the call after the change gives a wrong result")
    return problems


def judge_cells() -> list[str]:
    """Change the cell of one layer at a time."""
    model, twin, problems = Net().eval(), Net().eval(), []
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        for place in PLACES:

            def change(place: int = place) -> None:
                """Give the closure of a layer another number, in the model and in the twin."""
                for net in (model, twin):
                    net.layers[place].value.__closure__[0].cell_contents += 0.5

            problems += [f"cell {place}: {line}" for line in judge_call(ctx, model, twin, change)]
    return problems


def judge_classes() -> list[str]:
    """Change the class of one object at a time, in the order of the addresses, and take the change back."""
    model, twin, problems = Net().eval(), Net().eval(), []
    own, other = ([*net.layers, *net._buffers.values()] for net in (model, twin))
    order = sorted(range(len(own)), key=lambda index: id(own[index]))
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        for place in PLACES:
            pair = own[order[place]], other[order[place]]
            former = type(pair[0])

            def change(pair: tuple[object, ...] = pair, former: type = former) -> None:
                """Give the object another class, in the model and in the twin."""
                for changed in pair:
                    changed.__class__ = DoubledLayer if former is Layer else NamedTensor

            problems += [f"class {place}: {line}" for line in judge_call(ctx, model, twin, change)]
            for changed in pair:
                changed.__class__ = former
    return problems


def judge_arguments() -> list[str]:
    """Call the model with each of its buffers, and compare the result with the one of a twin and its buffer."""
    model, twin, problems = Net().eval(), Net().eval(), []
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        if not wait_for_replay(ctx, model):
            problems.append("arguments: no call replays")
        for place in range(LAYERS):
            name = f"table{place}"
            result = model(getattr(model, name))
            with ctx.unrecorded():
                if not torch.equal(result, twin(getattr(twin, name))):
                    problems.append(f"argument {place}: a buffer as the argument gives a wrong result")
    return problems


def judge_operators() -> list[str]:
    """Register a kernel for one operator at a time.  The kernel gives its argument back."""
    problems = []
    for name in OPERATORS:
        model, twin, libraries = Net().eval(), Net().eval(), []

        def change(name: str = name, libraries: list[object] = libraries) -> None:
            """Register the kernel from C++, so no state of Python changes."""
            library = torch._C._dispatch_library("IMPL", "aten", "AutogradCPU", "the test", 0)
            library.impl_t_t(name, "AutogradCPU")
            libraries.append(library)

        with CrucibleNative() as ctx, torch.no_grad():
            ctx.enable_region_replay(model)
            problems += [f"operator {name}: {line}" for line in judge_call(ctx, model, twin, change)]
            libraries.clear()
    return problems


def main() -> int:
    """Run each case and report."""
    torch.manual_seed(42)
    problems = [*judge_cells(), *judge_classes(), *judge_arguments(), *judge_operators()]
    for line in problems:
        print(f"  FAIL: {line}")
    if problems:
        return 1
    print("test_many_pins: each check passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())

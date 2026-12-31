#!/usr/bin/env python3
"""A change of the Python state ends a plan after any count of writes, or the state gives no plan.

The replay module watches the dicts, the classes and the functions that a
forward reads (replay_module.cpp).  CPython gives an event for a class only
while the class has a version tag.  A class gets 1000 tags in its life, and a
write after a read takes one.  Each case writes a watched state some thousand
times, changes the value that the forward reads, and compares each call with
the forward itself.

    counted FORM    the program counts its steps in a class.  No call gives a
                    wrong result, also at the write that takes the last tag.
                    Then the wrap refuses the model with the name of the class
    silent FORM     a class that never gets a tag, because its metaclass has an
                    own mro(), gives no plan
    watched FORM    a dict, an object, a global and a function give their event
                    after each count of writes, so the model still replays
    many sessions   the sessions of a process take no tag of torch.Tensor and of
                    its classes for good, so a model replays after any count of them

Usage:
    python test_worn_watches.py [CASE ...]

Exit 0 when each case passes, 1 otherwise.
"""

from __future__ import annotations

import collections
import sys
import types
from collections.abc import Callable
from pathlib import Path
from typing import Any

import torch
from torch import nn

sys.path.insert(0, str(Path(__file__).resolve().parent))

from case_runner import run_cases
from crucible_native import CrucibleNative, ReplayOutcome
from test_name_reader import fields_of

WIDTH = 8
# The steps of a program that counts them in a class: more than the tags of a class.
STEPS = 1200
# The writes of a dict, of an object and of a function.
WRITES = 3000
# The calls that make a plan, and the calls after a change.
CALLS = 30
# The tags that CPython gives a class, and the sessions of one process.  Each one takes two tags of torch.Tensor.
TAGS, SESSIONS = 1000, 600


class Net(nn.Module):
    """A layer times the number of a function."""

    def __init__(self, read: Callable[[], float]) -> None:
        """Make the layer from a fixed seed, and keep the function."""
        super().__init__()
        torch.manual_seed(5)
        self.lin = nn.Linear(WIDTH, WIDTH)
        self.read = read

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Run the layer, and read the number."""
        return self.lin(source) * self.read()


def is_right(ctx: CrucibleNative, model: Net) -> bool:
    """Call the model on a new input, and compare the result with the one of its own forward."""
    source = torch.rand(4, WIDTH)
    result = model(source)
    with ctx.unrecorded():
        return torch.equal(result, Net.forward(model, source))


def judge_counted(read: Callable[[], float], count: Callable[[int], Any], change: Callable[[int], Any],
                  counted: type) -> list[str]:
    """Count the steps of a program in a class, and change the number of the forward at each step.

    The calls of each step end with a replay, so a plan is live at each write.
    One of the writes takes the last tag of the class counted.  A class that
    derives from it can be the first one with no tag.
    """
    model = Net(read)
    wrong, replayed = [], 0
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        for _ in range(CALLS):
            model(torch.rand(4, WIDTH))
            ctx.flush()
        for step in range(STEPS):
            count(step)
            change(step)
            before = ctx.replay_outcomes[ReplayOutcome.DONE]
            if not is_right(ctx, model):
                wrong.append(step)
            for _ in range(CALLS):
                if ctx.replay_outcomes[ReplayOutcome.DONE] != before or ctx.replay_refusal is not None:
                    break
                model(torch.rand(4, WIDTH))
            replayed += int(ctx.replay_outcomes[ReplayOutcome.DONE] != before)
        refusal = str(ctx.replay_refusal)
    problems = [] if replayed > STEPS // 2 else [f"only {replayed} steps end with a replay"]
    problems += [f"{len(wrong)} calls give a wrong result, the first one at the step {wrong[0]}"] if wrong else []
    names = [cls.__qualname__ for cls in (counted, *counted.__subclasses__())]
    is_named = any(f"the class {name}," in refusal for name in names)
    return problems + ([] if is_named else [f"the refusal is {refusal!r}"])


def judge_changed(read: Callable[[], float], wear: Callable[[int], Any], change: Callable[[], Any],
                  refusal: str | None) -> list[str]:
    """Write a state many times, make a plan, and change the number of the forward one time.

    refusal is the text that the refusal must hold, or None for a state that
    must replay before the change.
    """
    model = Net(read)
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        for index in range(WRITES):
            wear(index)
            if index % 500 == 0:
                is_right(ctx, model)
                ctx.flush()
        for _ in range(CALLS):
            is_right(ctx, model)
            ctx.flush()
        replays = ctx.replay_outcomes[ReplayOutcome.DONE]
        change()
        wrong = 0
        for _ in range(CALLS):
            wrong += int(not is_right(ctx, model))
            ctx.flush()
        text = str(ctx.replay_refusal)
    problems = [f"{wrong} of {CALLS} calls after the change give a wrong result"] if wrong else []
    if (replays == 0) != (refusal is not None) or (refusal or "None") not in text:
        problems.append(f"{replays} calls replay, and the refusal is {text!r}")
    return problems


def judge_class_counter() -> list[str]:
    """Count the steps in the class that holds the number."""

    class Settings:
        """The numbers of a program."""

        scale, step = 2.0, 0

    return judge_counted(lambda: Settings.scale, lambda step: setattr(Settings, "step", step),
                         lambda step: setattr(Settings, "scale", float(step % 7 + 1)), Settings)


def judge_base_counter() -> list[str]:
    """Count the steps in the base of the class that the forward reads."""

    class Base:
        """The base that holds the count and the number."""

        scale, step = 2.0, 0

    class Derived(Base):
        """The class of the forward."""

    def count(step: int) -> None:
        """Write the base, whose write takes the tag of the derived class too."""
        Base.step = step

    return judge_counted(lambda: Derived.scale, count, lambda step: setattr(Base, "scale", float(step % 7 + 1)), Base)


class Meta(type):
    """A metaclass with an own mro(), whose classes get no tag."""

    def mro(cls) -> list[type]:
        """Return the same order as type.mro."""
        return super().mro()


class Ordered(metaclass=Meta):
    """The class that holds the number of a case."""

    scale = 2.0


def judge_own_order() -> list[str]:
    """Read a class whose metaclass gives the order of its bases."""
    return judge_changed(lambda: Ordered.scale, lambda _index: None, lambda: setattr(Ordered, "scale", 5.0),
                         "Ordered")


def judge_dict(write: Callable[[dict, int], Any], change: Callable[[dict], Any], make: type = dict) -> list[str]:
    """Write a dict that the forward reads."""
    table = make(scale=2.0, step=0)
    return judge_changed(lambda: table["scale"], lambda index: write(table, index), lambda: change(table), None)


def judge_object() -> list[str]:
    """Write an attribute of an object in a function whose bytecode CPython specializes."""
    config = types.SimpleNamespace(scale=2.0, step=0)

    def write(step: int) -> None:
        """Keep the step."""
        config.step = step

    return judge_changed(lambda: config.scale, write, lambda: setattr(config, "scale", 5.0), None)


SCALE = 2.0
STEP = 0


def judge_global() -> list[str]:
    """Write a global of this file."""

    def write(step: int) -> None:
        """Keep the step."""
        global STEP
        STEP = step

    def change() -> None:
        """Change the number of the forward."""
        global SCALE
        SCALE = 5.0

    return judge_changed(lambda: SCALE, write, change, None)


def judge_function(name: str, first: Any, second: Any) -> list[str]:
    """Write an attribute of a function that the forward calls: its defaults, its keyword defaults or its code."""

    def compute(scale: float = 2.0, *, factor: float = 1.0) -> float:
        """Return a number of the defaults."""
        return scale * factor

    first = getattr(compute, name) if first is None else first
    return judge_changed(lambda: compute(), lambda _index: setattr(compute, name, first),
                         lambda: setattr(compute, name, second), None)


def judge_keyword_default_in_place() -> list[str]:
    """Change one keyword default in the dict of the function, which gives no event of the function."""

    def compute(*, factor: float = 2.0) -> float:
        """Return the keyword default."""
        return factor

    defaults = compute.__kwdefaults__
    return judge_changed(lambda: compute(), lambda _index: None, lambda: defaults.update(factor=5.0), None)


def judge_sessions() -> list[str]:
    """Open more sessions than the tags of a class allow with no replay, and then some with one.  No session leaves
    torch.Tensor with no tag.  Each of the last ones replays, and the counts of the tags of torch.Tensor and of a class below
    it stay where the first one of them left them.  A class that gets no tag keeps its mark after give_back_tags, so it still
    gives no plan."""
    problems, counts, most, model = [], [], 0, Net(lambda: 2.0)
    for _ in range(SESSIONS):
        with CrucibleNative(), torch.no_grad():
            model(torch.rand(4, WIDTH))
        most = max(most, fields_of(torch.Tensor)[2])
    if most >= TAGS:
        problems.append(f"torch.Tensor got {most} tags in {SESSIONS} sessions with no replay, and a class gets {TAGS}")
    for turn in range(5):
        with CrucibleNative() as ctx, torch.no_grad():
            ctx.enable_region_replay(model)
            for _ in range(CALLS):
                is_right(ctx, model)
                ctx.flush()
            if ctx.replay_outcomes[ReplayOutcome.DONE] == 0:
                problems.append(f"no call of the session {turn} after {SESSIONS} others replays: {ctx.replay_refusal}")
            module = ctx._dispatch.replay_module()
        counts.append([fields_of(cls)[2] for cls in (torch.Tensor, nn.Parameter)])
    if any(now > first for later in counts[1:] for now, first in zip(later, counts[0])):
        problems.append(f"the tags of torch.Tensor and of torch.nn.Parameter grow with the sessions: {counts}")
    module.give_back_tags(Ordered, 10)
    for wrong in ((), (Ordered,), (model, 1), (Ordered, 1.0), (Ordered, -1)):
        try:
            module.give_back_tags(*wrong)
            problems.append(f"give_back_tags takes {wrong}")
        except (TypeError, OverflowError):
            pass
    return problems + judge_own_order()


OTHER_CODE = (lambda scale=2.0, *, factor=1.0: scale + factor + 40.0).__code__

CASES: dict[str, Callable[[], list[str]]] = {
    "counted class": judge_class_counter,
    "counted base": judge_base_counter,
    "silent class": judge_own_order,
    "watched dict": lambda: judge_dict(lambda table, step: table.update(step=step),
                                       lambda table: table.update(scale=5.0)),
    "watched dict, keys come and go": lambda: judge_dict(
        lambda table, step: (table.update({f"name{step}": step}), table.pop(f"name{step}")),
        lambda table: table.__ior__({"scale": 5.0})),
    "watched dict, keys of another kind": lambda: judge_dict(
        lambda table, step: (table.update({step: step}), table.pop(step)),
        lambda table: (table.clear(), table.update(scale=5.0))),
    "watched ordered dict": lambda: judge_dict(lambda table, step: table.update(step=step),
                                               lambda table: table.update(scale=5.0), collections.OrderedDict),
    "watched object": judge_object,
    "watched global": judge_global,
    "watched defaults": lambda: judge_function("__defaults__", (2.0,), (5.0,)),
    "watched keyword defaults": lambda: judge_function("__kwdefaults__", {"factor": 1.0}, {"factor": 5.0}),
    "watched keyword default in place": judge_keyword_default_in_place,
    "watched code": lambda: judge_function("__code__", None, OTHER_CODE),
    "many sessions": judge_sessions,
}


def main(names: list[str]) -> int:
    """Run the named cases, or each case (run_cases)."""
    torch.set_num_threads(1)
    return run_cases("test_worn_watches", CASES, names)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

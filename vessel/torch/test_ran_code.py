#!/usr/bin/env python3
"""A model with much code gets a walk of the code that its forwards ran, and its plans miss no write.

The walk of the pins takes the names of all code that a model can reach.  A library
such as transformers has too much of it, so a walk past its bounds takes the code
objects that a traced forward ran (_PinWalk of replay_pins.py).

Each case of the first kind is one of test_late_writes.py with its form and its
judge, and the bounds are 0, so each model gets such a walk.

    ran ...         the write reaches a value on a way that ran no code of the program in
                    the traced forward, or code that starts before it: a hit of a memo, a
                    generator, a function that code of C calls, a name that is absent, and
                    a function that gets another code object
    switch          a model that passes the bounds changes to such a walk, and its plan
                    watches the same dicts, classes and functions as with the bounds at 0
    own code        the walk and the refusal run no code of the program: no property for __class__ or for
                    __dict__, no __getattribute__, no __iter__, no items(), no __repr__ and no
                    hash of a class
    changed class   a class gets an own __getattribute__ between two walks, and the second walk asks the class again
    type variable   a global typing.TypeVar gives no error and a plan
    other path      a forward that takes another path after its plan gets a plan of that path, because
                    the walk keeps the code of the forwards before

Usage:
    python test_ran_code.py [CASE ...]

Exit 0 when each case passes, 1 otherwise.
"""

from __future__ import annotations

import functools
import logging
import sys
from collections.abc import Callable, Iterator
from contextlib import contextmanager
from pathlib import Path
from typing import Any

import torch

sys.path.insert(0, str(Path(__file__).resolve().parent))

import replay_pins
import test_late_writes
from case_runner import run_cases
from crucible_native import CrucibleNative, ReplayOutcome
from replay_pins import ReplayPins
from test_late_writes import CALLS_BEFORE, WIDTH, Case, make_space

RATE = "config.other, box = 1.0, {'rate': 2.0}\n"
CASES = {
    "hit of a memo that ends": Case(
        RATE + "@functools.lru_cache\ndef load(_key): return box['rate']\nload(0)", "load(0)",
        "box.update(rate=5.0), load.cache_clear()"),
    "hit of a memo that pushes an entry out": Case(
        RATE + "@functools.lru_cache(maxsize=1)\ndef load(_key): return box['rate']\nload(0)", "load(0)",
        "box.update(rate=5.0), load(1)"),
    "hit of a cached property": Case(
        RATE + "class Kind:\n    @functools.cached_property\n    def rate(self): return box['rate']\nthing = Kind()\nthing.rate",
        "thing.rate", "box.update(rate=5.0), vars(thing).clear()"),
    "generator that goes on": Case(
        RATE + "def steps():\n    while True: yield box['rate']\nstep = steps()\nnext(step)", "next(step)",
        "box.update(rate=5.0)", has_plan=False),
    "generator behind a scope that goes on": Case(
        RATE + "import contextlib\n@contextlib.contextmanager\ndef scope():\n    yield 1.0\n    config.other = box['rate']\n"
        "def load():\n    held = scope()\n    held.__enter__()\n    return held\nheld = [load()]\n"
        "def leave():\n    held[0].__exit__(None, None, None)\n    held[0] = load()\n    return config.other",
        "leave()", "box.update(rate=5.0)", has_plan=False),
    "coroutine that goes on": Case(
        RATE + "async def steps():\n    while True: await turn()\nclass turn:\n    def __await__(self): yield box['rate']\n"
        "step = steps()\nstep.send(None)", "step.send(None)", "box.update(rate=5.0)", has_plan=False),
    # The walk stops at a logger, so only the trace hears these two.
    "generator on a logger that goes on": Case(
        RATE + "import logging\ndef steps():\n    while True: yield box['rate']\nlog = logging.getLogger('ran code')\n"
        "log.step = steps()\nnext(log.step)", "next(log.step)", "box.update(rate=5.0)", has_plan=False),
    "generator on a logger that gets an error": Case(
        RATE + "import logging\ndef steps():\n    rate = 1.0\n    while True:\n        try: yield rate\n"
        "        except KeyError: rate = box['rate']\nlog = logging.getLogger('ran code')\nlog.step = steps()\nnext(log.step)",
        "log.step.throw(KeyError)", "box.update(rate=5.0)", has_plan=False),
    "object with an own __dict__": Case(
        "class Kind:\n    __dict__ = property(lambda self: {})\nthing = Kind()\nthing.scale = 2.0", "thing.scale",
        "setattr(thing, LATE, 5.0)", has_plan=False),
    "key of a sort": Case(
        RATE + "def key(row): return -row * box['rate']\nrows = (1.0, 2.0)", "sorted(rows, key=key)[0]", "box.update(rate=-1.0)"),
    "hash of a key": Case(
        RATE + "class Key:\n    def __hash__(self): return int(box['rate'])\n    def __eq__(self, other): return True\n"
        "table = {Key(): 2.0}", "table.get(Key(), 5.0)", "box.update(rate=3.0)"),
    "index of an object": Case(
        RATE + "class Place:\n    def __index__(self): return int(box['rate']) - 2\nplace = Place()", "(2.0, 3.0, 4.0, 5.0)[place]",
        "box.update(rate=5.0)"),
    "property": Case(
        RATE + "class Kind:\n    @property\n    def rate(self): return box['rate']\nthing = Kind()", "thing.rate", "box.update(rate=5.0)"),
    "descriptor": Case(
        RATE + "class Rate:\n    def __get__(self, holder, cls=None): return box['rate']\nclass Kind:\n    rate = Rate()\nthing = Kind()",
        "thing.rate", "box.update(rate=5.0)"),
    "__getattr__ of a class": Case(
        RATE + "class Kind:\n    def __getattr__(self, name): return box['rate']\nthing = Kind()", "thing.rate", "box.update(rate=5.0)"),
    "attribute that is absent": Case(
        "def load():\n    try:\n        return config.late_rate\n    except AttributeError:\n        return 2.0", "load()",
        "setattr(config, 'late' + '_rate', 5.0)"),
    "global that is absent": Case(
        "def load():\n    try:\n        return late_rate\n    except NameError:\n        return 2.0", "load()",
        "globals().update({'late' + '_rate': 5.0})"),
    "name of a module that is absent": Case(
        "import math\ndef load():\n    try:\n        return math.late_rate\n    except AttributeError:\n        return 2.0", "load()",
        "setattr(math, 'late' + '_rate', 5.0)"),
    "attribute of a class that is absent": Case(
        "class Kind: pass\ndef load(): return getattr(Kind, 'late_rate', 2.0)", "load()", "setattr(Kind, 'late' + '_rate', 5.0)"),
    "code of a function that ran": Case(
        "def load(): return 2.0\ndef other(): return 5.0", "load()", "setattr(load, '__code__', other.__code__)"),
    "code of a function that did not run": Case(
        RATE + "def load(): return 1.0\ndef other(): return 5.0\ndef pick(): return load() if box['rate'] > 3.0 else 2.0", "pick()",
        "setattr(load, '__code__', other.__code__), box.update(rate=4.0)"),
    "default of a function that did not run": Case(
        "def load(rate=2.0): return 1.0", "load.__defaults__[0]", "setattr(load, '__defaults__', (5.0,))"),
    "attribute of a function that did not run": Case(
        "def load(): return 1.0\nload.rate = 2.0", "load.rate", "setattr(load, 'ra' + 'te', 5.0)"),
    "name of a function that did not run": Case(
        "def load(): return 1.0", "2.0 if load.__name__ == 'load' else 5.0", "setattr(load, '__na' + 'me__', 'other')"),
    # The block of ConvNeXt in torchvision holds the order of the dimensions in two lists.
    "lists of the dimensions in a block of ConvNeXt": Case(
        "class Permute(nn.Module):\n    def __init__(self, dims):\n        super().__init__()\n        self.dims = dims\n"
        "    def forward(self, source): return torch.permute(source, self.dims)\n"
        "class Block(nn.Module):\n    def __init__(self):\n        super().__init__()\n        self.block = nn.Sequential(\n"
        "            nn.Conv2d(2, 2, 3, padding=1, groups=2), Permute([0, 2, 3, 1]), nn.LayerNorm(2), nn.Linear(2, 4), nn.GELU(),\n"
        "            nn.Linear(4, 2), Permute([0, 3, 1, 2]))\n        self.layer_scale = nn.Parameter(torch.full((2, 1, 1), 0.5))\n"
        "    def forward(self, source):\n        grid = source.view(1, 2, 4, 4)\n"
        "        return (self.layer_scale * self.block(grid) + grid * 1.0).flatten()",
        "None", "[model.block[place].dims.__setitem__(slice(None), order) for place, order in ((1, [0, 3, 2, 1]), (6, [0, 3, 2, 1]))]",
        "Block()"),
    "method that another class gets": Case(
        "class Low:\n    def rate(self): return 2.0\nclass High(Low):\n    def rate(self): return 5.0\nthing = Low()", "thing.rate()",
        "setattr(thing, '__class__', High)"),
}


@contextmanager
def each_model_by_ran_code() -> Iterator[None]:
    """Give each model a walk of the code that its forwards ran."""
    kept = replay_pins._MOST_VALUES, replay_pins._MOST_FUNCTIONS
    replay_pins._MOST_VALUES = replay_pins._MOST_FUNCTIONS = -1
    try:
        yield
    finally:
        replay_pins._MOST_VALUES, replay_pins._MOST_FUNCTIONS = kept


def judge_ran(name: str) -> list[str]:
    """Run one case with a walk of the code that ran."""
    test_late_writes.CASES[name] = CASES[name]
    with each_model_by_ran_code():
        return test_late_writes.judge(name)


def pins_of(case: Case) -> tuple[ReplayPins | None, int]:
    """The pins of the plan of a model that ran some calls, and the count of its replays."""
    space, kept, make_state = make_space(case), [], ReplayPins.pinned_state
    ReplayPins.pinned_state = lambda pins: kept.append(pins) or make_state(pins)
    try:
        with CrucibleNative() as ctx, torch.no_grad():
            ctx.enable_region_replay(space["model"])
            for _ in range(CALLS_BEFORE):
                space["model"](torch.rand(4, WIDTH))
                ctx.flush()
            return kept[-1] if kept else None, ctx.replay_outcomes[ReplayOutcome.DONE]
    finally:
        ReplayPins.pinned_state = make_state


def judge_switch() -> list[str]:
    """Let a model with many functions pass the bound, and compare its pins with the ones of the bound at 0."""
    many = Case("class Kind:\n    rate = 2.0\n" + "".join(f"    def step{place}(self): return self.name{place}\n" for place in range(1500))
                + "thing = Kind()", "thing.rate", "None")
    by_bound, replays = pins_of(many)
    with each_model_by_ran_code():
        by_rule, _ = pins_of(many)
    if by_bound is None or by_rule is None or not replays:
        return [f"{replays} calls of the large model replay"]
    problems = [] if by_bound.ran is not None else ["the large model has a walk of all code"]
    small, _ = pins_of(many._replace(setup="class Kind:\n    rate = 2.0\nthing = Kind()"))
    problems += [] if small is not None and small.ran is None else ["a small model has no walk of all code"]
    for field in ("dicts", "types", "functions", "objects", "cells", "codes", "ran", "unwatched"):
        found = [len(getattr(pins, field)) for pins in (by_bound, by_rule)]
        problems += [] if found[0] == found[1] else [f"{field}: {found[0]} by the bound and {found[1]} by the rule"]
    return problems


def judge_own_code() -> list[str]:
    """Let a forward read objects whose class has code for each question of a walk, and count the runs of it."""
    setup = """
import logging
RUNS, GATE = [], logging.getLogger("own code")
def told(name):
    def run(self, *args):
        if GATE.disabled: RUNS.append(name)
        return {"__iter__": lambda: iter(()), "items": lambda: (), "keys": lambda: (), "__repr__": lambda: "a key",
                "__class__": lambda: type(self), "__dict__": lambda: {}}[name]()
    return run
class Meta(type):
    def __hash__(cls):
        if GATE.disabled: RUNS.append("the hash of a class")
        return type.__hash__(cls)
class Key(metaclass=Meta):
    __repr__ = told("__repr__")
class Table(dict):
    items, keys, __iter__ = told("items"), told("keys"), told("__iter__")
class Row(tuple):
    __iter__ = told("__iter__")
class Other:
    __class__ = property(told("__class__"))
class Shown:
    __dict__ = property(told("__dict__"))
class Asked:
    rate = property(lambda self: 1.0)
    def __getattribute__(self, name):
        if GATE.disabled: RUNS.append(f"__getattribute__ for {name}")
        return object.__getattribute__(self, name)
KEY = Key()
table, row, other, shown, asked = Table({KEY: 2.0}), Row((1.0, 2.0)), Other(), Shown(), Asked()
other.rate = 2.0
"""
    space = make_space(Case(setup, "table[KEY] * row[1] * other.rate * asked.rate * (1.0 if shown else 2.0)", "None"))
    # The walk leaves a logger out, so the switch of the count is one.
    gate, wrong = logging.getLogger("own code"), []
    steps = ((replay_pins._PinWalk, "__init__"), (ReplayPins, "refusal_of"))

    def count_in(step: Callable[..., Any]) -> Callable[..., Any]:
        """Count the runs of the code of the program inside of a step alone, and not in the forward."""

        def run(*args: Any, **options: Any) -> Any:
            """Run the step with the count."""
            gate.disabled = True
            try:
                return step(*args, **options)
            finally:
                gate.disabled = False

        return run

    originals = [vars(owner)[name] for owner, name in steps]
    for (owner, name), original in zip(steps, originals, strict=True):
        setattr(owner, name, count_in(original))
    try:
        with CrucibleNative() as ctx, torch.no_grad():
            ctx.enable_region_replay(space["model"])
            for call in range(CALLS_BEFORE):
                source = torch.rand(4, WIDTH)
                if not torch.equal(space["model"](source), type(space["model"]).forward(space["model"], source)):
                    wrong.append(call)
                ctx.flush()
    finally:
        for (owner, name), original in zip(steps, originals, strict=True):
            setattr(owner, name, original)
    problems = [f"the walk runs {sorted(set(space['RUNS']))} of the program"] if space["RUNS"] else []
    return problems + ([f"the calls {wrong} are wrong"] if wrong else [])


def judge_changed_class() -> list[str]:
    """Give a class an own __getattribute__ between two walks, and look that the second one runs none of that code.  So what
    a walk knows of a class ends with the walk."""
    space = make_space(Case(
        "RUNS = []\nclass Kind: pass\nthing = Kind()\nthing.rate = Kind.rates = [2.0]\ndef tell(self, name):\n    RUNS.append(name)\n"
        "    return object.__getattribute__(self, name)", "thing.rate[0]", "None"))
    problems = []
    for step in ("first", "second"):
        pins = ReplayPins(space["model"], frozenset())
        problems += [f"the {step} walk runs __getattribute__ of the program for {space['RUNS']}"] if space["RUNS"] else []
        if not any(held.parts[0][0] is vars(space["Kind"])["rates"] for held in pins.held_lists):
            problems.append(f"the {step} walk does not hold the list of the object")
        space["Kind"].__getattribute__ = space["tell"]
    return problems


def judge_type_variable() -> list[str]:
    """Let a helper of the forward read a type variable, as generic code does."""
    pins, replays = pins_of(Case("T = typing.TypeVar('T')\ndef same(value): return typing.cast(T, value)", "same(2.0)", "None"))
    return [] if pins is not None and replays else [f"{replays} calls replay beside a type variable"]


def judge_other_path() -> list[str]:
    """Change the path of a forward after its plan, and look that later calls replay and are right."""
    space = make_space(Case(RATE + "def load_low(): return 2.0\ndef load_high(): return 3.0",
                            "load_high() if box['rate'] > 3.0 else load_low()", "box.update(rate=4.0)"))
    model, replays, wrong = space["model"], [], []
    with each_model_by_ran_code(), CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        for change in (lambda: None, space["change"]):
            change()
            before = ctx.replay_outcomes[ReplayOutcome.DONE]
            for call in range(CALLS_BEFORE):
                source = torch.rand(4, WIDTH)
                result = model(source)
                ctx.flush()
                with ctx.unrecorded():
                    wrong += [] if torch.equal(result, type(model).forward(model, source)) else [call]
            replays.append(ctx.replay_outcomes[ReplayOutcome.DONE] - before)
    problems = [] if all(replays) else [f"{replays} calls replay on the two paths"]
    return problems + ([f"the calls {wrong} are wrong"] if wrong else [])


def main(names: list[str]) -> int:
    """Run the named cases, or each case (run_cases)."""
    torch.set_num_threads(1)
    return run_cases("test_ran_code", {**{f"ran {name}": functools.partial(judge_ran, name) for name in CASES},
                                       "switch": judge_switch, "own code": judge_own_code,
                                       "type variable": judge_type_variable, "changed class": judge_changed_class,
                                       "other path": judge_other_path}, names)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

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
    library    the same for a name that the forward reads in a module or in a
               class of a library: a constant of math and of numpy, a name of an
               import inside the forward, of a module in a module, of a class and
               of its base, a name that the forward computes, a function of the
               builtins, and a global of the code of a library.  A name that the
               forward does not read keeps the plan
    ways       the same for a module or a class that the forward gets as an
               argument, as an attribute, from a closure, a default or a dict, for
               a name that it did not have before the change, and for a class that
               takes the name of its base (FACTORS)
    new        an attribute that a parameter, a buffer, another tensor or a
               function did not have ends the plan of a forward that asks for it.
               Another attribute keeps the plan.  A forward that gives a tensor of
               the module an attribute gets no plan
    errors     a program in C changes the dict while an error is set.  The error
               comes out as it was, for a plain name and for one whose compare
               with a name of the forward raises an error of its own.  The
               check module of test/vessel_thp_variable_module.cpp is this
               program, from the folder test of the build that CRUCIBLE_BUILD_DIR
               names
"""

from __future__ import annotations

import builtins
import fractions
import functools
import importlib.machinery
import math
import numbers
import operator
import statistics
import sys
from collections.abc import Callable
from pathlib import Path
from typing import Any, NamedTuple

import numpy
import torch
from torch import nn

sys.path.insert(0, str(Path(__file__).resolve().parent))

from case_runner import run_cases
from crucible_native import CrucibleNative, ReplayOutcome
from test_thp_variable import load_module

WIDTH = 8
WARM_CALLS = 24
INPUTS = [torch.randn(4, WIDTH, generator=torch.Generator().manual_seed(900 + call)) for call in range(WARM_CALLS)]

# A tensor that a forward reaches by a global.
HELD = torch.ones(1)
# The global that the forward reads, and one that it does not read.
SCALE = 2.0
NOISE = 0
# The parts of a name that a forward computes.
PARTS = ("p", "i")
# A module of a library in a dict of the program.
BACKENDS = {"math": math}
# The value of a name that a module or a class does not have.
ABSENT = object()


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


class ConstantNet(Net):
    """A net that reads a constant of math."""

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Scale the result by math.pi."""
        return self.layer(source) * math.pi


class NumpyNet(Net):
    """A net that reads a constant of numpy."""

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Scale the result by numpy.pi."""
        return self.layer(source) * numpy.pi


class ImportNet(Net):
    """A net whose forward imports the module of its constant."""

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Scale the result by a constant of a module that no global names."""
        import cmath

        return self.layer(source) * cmath.pi


class InnerModuleNet(Net):
    """A net that reads a name of a module in a module."""

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Scale the result by a name that the program gave the module importlib.machinery."""
        return self.layer(source) * importlib.machinery.scale


class ClassNet(Net):
    """A net that reads an attribute of a class of a library."""

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Scale the result by an attribute that the program gave the class Fraction or a base of it."""
        return self.layer(source) * fractions.Fraction.scale


class ComputedNet(Net):
    """A net that computes the name of its constant."""

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Scale the result by math.pi."""
        return self.layer(source) * getattr(math, "".join(PARTS))


class BuiltinNet(Net):
    """A net that calls a function of the builtins."""

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Scale the result by an absolute value."""
        return self.layer(source) * abs(-2.0)


class FactorNet(Net):
    """A net that holds a module and a class of a library, and the function that gives the scale of its result."""

    def __init__(self, seed: int, factor: Callable[[FactorNet], float]) -> None:
        """Make the layer from the seed, and keep the function."""
        super().__init__(seed)
        self.backend = math
        self.kind = fractions.Fraction
        self.register_buffer("table", torch.ones(WIDTH))
        self.factor = factor

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Scale the result by the value that the function gives."""
        return self.layer(source) * self.factor(self)


def read_pi(module: Any) -> float:
    """Read pi of the module that the caller gives."""
    return module.pi


def read_default(_net: FactorNet, module: Any = math) -> float:
    """Read pi of a module that is a default."""
    return module.pi


def make_reader(module: Any) -> Callable[[FactorNet], float]:
    """Give a function that reads pi of a module in its closure."""
    return lambda _net: module.pi


class Factor(NamedTuple):
    """One way to read a name of a library: the function, then the module or the class, the name and the new value of
    the change, and the holder and the value of the name before it, or None for a name that stays as it is."""

    read: Callable[[FactorNet], float]
    holder: Any
    name: str
    value: Any = 3.0
    first: tuple[Any, float] | None = None


FACTORS = {
    "module as an argument": Factor(lambda _net: read_pi(math), math, "pi"),
    "module in an attribute": Factor(lambda net: net.backend.pi, math, "pi"),
    "module in a closure": Factor(make_reader(math), math, "pi"),
    "module in a default": Factor(read_default, math, "pi"),
    "module in a dict": Factor(lambda _net: BACKENDS["math"].pi, math, "pi"),
    "class in an attribute": Factor(lambda net: net.kind.scale, fractions.Fraction, "scale",
                                    first=(fractions.Fraction, 2.0)),
    "class that takes the name of its base": Factor(lambda _net: fractions.Fraction.scale, fractions.Fraction, "scale",
                                                    first=(numbers.Rational, 2.0)),
    "name that a module did not have": Factor(lambda net: net.backend.scale if hasattr(net.backend, "scale") else 2.0,
                                              math, "scale"),
    "name that a class did not have": Factor(lambda net: net.kind.scale if hasattr(net.kind, "scale") else 2.0,
                                             fractions.Fraction, "scale"),
    "computed name of a module in an attribute": Factor(lambda net: getattr(net.backend, "".join(PARTS)), math, "pi"),
    "computed name of a class": Factor(lambda net: getattr(net.kind, "".join(PARTS)), fractions.Fraction, "pi",
                                       first=(fractions.Fraction, 2.0)),
    "computed key of the dict of a module": Factor(lambda _net: vars(math)["".join(PARTS)], math, "pi"),
    "reader with a computed name": Factor(lambda _net: operator.attrgetter("".join(PARTS))(math), math, "pi"),
    "global of the code of a library": Factor(lambda _net: statistics.NormalDist(0.0, 1.0).pdf(0.5), statistics, "tau"),
}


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


def judge_change(change: Callable[[], None], keeps_plan: bool, make: Callable[[int], Net] = Net) -> list[str]:
    """Give a model a plan, change a name, and look at the plan and at the next results."""
    global SCALE
    model, twin = make(1), make(1)
    problems = []
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        for source in INPUTS:
            model(source)
            ctx.flush()
        before, stale = ctx.replay_outcomes[ReplayOutcome.DONE], ctx.replay_counts()["stale_calls"]
        if before == 0:
            problems.append(f"the model does not replay: {ctx.replay_refusal}, {dict(ctx.replay_refusals)}")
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


def judge_library(make: Callable[[int], Net], holder: Any, name: str, value: Any, keeps_plan: bool = False,
                  first: tuple[Any, float] | None = None) -> list[str]:
    """Give a name of a module or of a class of a library a new value, and put the old state back after the case.

    first is a module or a class that gets the name before the case, with its value.
    """
    owners = [holder] if first is None else [holder, first[0]]
    kept = [(owner, vars(owner).get(name, ABSENT)) for owner in owners]
    if first is not None:
        setattr(first[0], name, first[1])
    try:
        return judge_change(lambda: setattr(holder, name, value), keeps_plan, make)
    finally:
        for owner, before in kept:
            if before is not ABSENT:
                setattr(owner, name, before)
            elif name in vars(owner):
                delattr(owner, name)


def judge_factor(factor: Factor) -> list[str]:
    """Change the name that a net of FactorNet reads in its own way (judge_library)."""
    return judge_library(functools.partial(FactorNet, factor=factor.read), factor.holder, factor.name, factor.value,
                         first=factor.first)


def judge_new_attribute(holder_of: Callable[[FactorNet], Any], name: str = "scale",
                        asked: str = "scale") -> list[str]:
    """Give an object that a net reaches an attribute that it did not have, and that the forward asks for or not."""
    nets: list[FactorNet] = []

    def make(seed: int) -> FactorNet:
        """Make a net that asks the object for the attribute."""
        nets.append(FactorNet(seed, lambda net: getattr(holder_of(net), asked, 2.0)))
        return nets[-1]

    def change() -> None:
        """Set the attribute."""
        for net in nets:
            setattr(holder_of(net), name, 3.0)

    try:
        return judge_change(change, name != asked, make)
    finally:
        for net in nets:
            vars(holder_of(net)).pop(name, None)


def judge_written_attribute() -> list[str]:
    """Call a forward that gives its weight an attribute, which a replay would not do."""
    model = FactorNet(1, lambda net: setattr(net.layer.weight, "calls", 1) or 2.0)
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        for source in INPUTS:
            vars(model.layer.weight).clear()
            model(source)
            ctx.flush()
            if not hasattr(model.layer.weight, "calls"):
                return ["a replay gives the weight no attribute"]
        refusal = str(ctx.replay_refusal)
    return [] if "wrote" in refusal and "calls" in refusal else [f"the refusal is {refusal!r}"]


CASES: dict[str, Callable[[], list[str]]] = {
    "constant of math": lambda: judge_library(ConstantNet, math, "pi", 3.0),
    "constant of math that the forward does not read": lambda: judge_library(ConstantNet, math, "e", 3.0, True),
    "constant of numpy": lambda: judge_library(NumpyNet, numpy, "pi", 3.0),
    "constant of an import": lambda: judge_library(ImportNet, sys.modules["cmath"], "pi", 3.0),
    "name of a module in a module": lambda: judge_library(InnerModuleNet, importlib.machinery, "scale", 3.0,
                                                          first=(importlib.machinery, 2.0)),
    "attribute of a class": lambda: judge_library(ClassNet, fractions.Fraction, "scale", 3.0,
                                                  first=(fractions.Fraction, 2.0)),
    "attribute of the base of a class": lambda: judge_library(ClassNet, numbers.Rational, "scale", 3.0,
                                                              first=(numbers.Rational, 2.0)),
    "computed name": lambda: judge_library(ComputedNet, math, "pi", 3.0),
    "function of the builtins": lambda: judge_library(BuiltinNet, builtins, "abs", lambda _value: 3.0),
    **{name: functools.partial(judge_factor, factor) for name, factor in FACTORS.items()},
    "new attribute of a parameter": lambda: judge_new_attribute(lambda net: net.layer.weight),
    "new attribute of a buffer": lambda: judge_new_attribute(lambda net: net.table),
    "new attribute of another tensor": lambda: judge_new_attribute(lambda _net: HELD),
    "new attribute of a function": lambda: judge_new_attribute(lambda _net: read_pi),
    "new attribute that the forward does not ask for": lambda: judge_new_attribute(
        lambda net: net.layer.weight, "other"),
    "new attribute with a computed name": lambda: judge_new_attribute(
        lambda net: net.layer.weight, "pi", "".join(PARTS)),
    "attribute that the forward writes": judge_written_attribute,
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

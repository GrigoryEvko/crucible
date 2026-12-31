#!/usr/bin/env python3
"""What a try of a plan costs the program: no walk for a region that a scan refuses, and no garbage collection.

    scan        a forward whose region holds a refused op runs with no walk of the pins and
                with no trace of its calls.  The refusal names the same op and the same line
                as a prepare names, and only its first try looks for the line
    line        a try whose forward ran other ops than the region leaves no line for it
    other       a refused region says nothing about a call that runs other ops: the usual
                calls of the model keep their plan, and a model whose reason ends replays
    results     each result of the calls of a refused region is the one of the forward, and
                an error of the forward comes out as it is
    collector   the walk of the pins and the steps after the traced forward run with the
                garbage collector off.  It is on again
                after each way out, also after an error of the walk and after an error that a
                signal handler raises inside of it, and it stays off when it was off before.
                A walk or a step that leaves many objects causes a collection of the young
                ones alone
    gap         a write at any point of the call that makes a plan, by an attribute, a dict, a
                class, a global, a default, a cell or a slot, leaves no plan with the former
                object: a later change of the new one shows in the next call
    silent      the same for nine writes with no event of CPython, such as a new __dict__ of a
                function or a new class of an object
    forward     the same for each of these writes at each instruction of the traced forward
    heard       the same for a default, a base class, a module of sys.modules and a name in a
                module of torch.  Such a write costs the program one try and no replay after it
    library     the same for a function in a module of torch that only code of torch names
    taken back  two finalizers write a name inside of the traced forward, and the second one takes
                it back.  The forward reads another entry between them, and a later change of the
                usual entry shows in the next call
    replaced    each of these writes after some replays gives the number of the new object at
                once
    finalizer   the same for a garbage cycle whose finalizer writes the state
    log         a log of the replay module holds each write of what a try listens to, and no
                other one, and its end leaves the watch of a plan
    memory      the walk frees what it drops with no collection, so it holds little more at
                its peak than what the pins keep
    compare     same_bytes gives the answer of same_bits, which compares with the ops of
                PyTorch: for each element type, NaN, the two zeros, views, an alias, tensors
                with no element, another type and another shape.  It judges no sparse and no
                quantized tensor, no conjugate and no negative view and no subclass

Usage:
    python test_plan_start.py [CASE ...]

Exit 0 when each case passes, 1 otherwise.
"""

from __future__ import annotations

import builtins
import contextlib
import functools
import gc
import itertools
import logging
import signal
import sys
import threading
import tracemalloc
import types
import weakref
from collections.abc import Callable, Iterator
from pathlib import Path
from typing import Any
from unittest import mock

import torch
from torch import nn

sys.path.insert(0, str(Path(__file__).resolve().parent))

import crucible_native
from case_runner import run_cases, wait_for_regions
from crucible_native import (CrucibleNative, ForwardTrace, NameRecorder, ReplayOutcome, ReplayPins, StateLog, run_uncollected,
                             same_bits)

WIDTH = 8
# The calls up to a sure replay of a new model, and the calls that hold some tries of a refused input.
WARM_CALLS, REFUSED_CALLS = 24, 200


class Gate(nn.Module):
    """A layer that reads a value on the host, writes a buffer in place or takes the rows of a mask while told so."""

    def __init__(self, reason: str) -> None:
        """Make the layer, and keep the reason of the refusal, or none."""
        super().__init__()
        torch.manual_seed(5)
        self.lin = nn.Linear(WIDTH, WIDTH)
        self.register_buffer("total", torch.zeros(WIDTH))
        self.reason = reason

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """The layer, with the op of the reason."""
        result = torch.relu(self.lin(source))
        if self.reason == "host read" and result.sum() < -1.0:
            result = result + 1.0
        if self.reason == "write":
            self.total.add_(1.0)
        if self.reason == "sizes":
            result = result[result > 0.0]
        if self.reason == "error":
            raise ValueError("the forward stops")
        return result * 2.0


# Each reason, the outcome that names it, and a part of the line of the program that causes it.
REASONS: dict[str, tuple[ReplayOutcome, str]] = {
    "host read": (ReplayOutcome.HOST_READ, 'if self.reason == "host read"'),
    "write": (ReplayOutcome.MUTATES_INPUT, "self.total.add_"),
    "sizes": (ReplayOutcome.DYNAMIC_SHAPE, "result[result > 0.0]"),
}


def line_with(text: str) -> int:
    """The number of the first line of this file, after the class Gate begins, that holds a text."""
    lines = Path(__file__).read_text(encoding="utf-8").splitlines()
    first = next(place for place, line in enumerate(lines) if line.startswith("class Gate"))
    return next(place for place, line in enumerate(lines, 1) if place > first and text in line)


@contextlib.contextmanager
def count_steps() -> Iterator[dict[str, int]]:
    """Count the walks, the traces of the calls and the traces of the lines alone that run in the block."""
    counts = {"walks": 0, "traces": 0, "line traces": 0}

    class CountedPins(ReplayPins):
        """Pins that count their walk."""

        def __init__(self, *args: Any) -> None:
            """Count the walk, and run it."""
            counts["walks"] += 1
            super().__init__(*args)

    def make_trace(*args: Any, last_op: int | None = None, **options: Any) -> ForwardTrace:
        """Count a trace by its kind, and make it."""
        counts["traces" if last_op is None else "line traces"] += 1
        return ForwardTrace(*args, last_op=last_op, **options)

    with mock.patch.object(crucible_native, "ReplayPins", CountedPins), mock.patch.object(
            crucible_native, "ForwardTrace", make_trace):
        yield counts


def call_model(ctx: CrucibleNative, model: nn.Module, source: torch.Tensor, calls: int) -> list[torch.Tensor]:
    """Call a model some times, and let the background thread finish after each call."""
    results = []
    for _ in range(calls):
        results.append(model(source))
        ctx.flush()
    return results


def judge_scan() -> list[str]:
    """Call a model with each reason for some tries, and count the steps of the tries."""
    problems = []
    for reason, (outcome, text) in REASONS.items():
        model = Gate(reason).eval()
        with CrucibleNative() as ctx, torch.no_grad(), count_steps() as counts:
            ctx.enable_region_replay(model)
            call_model(ctx, model, torch.randn(4, WIDTH), REFUSED_CALLS)
            tries, told = ctx.prepare_outcomes[outcome], str(ctx.replay_refusal)
            before = ctx.replay_refusals["no region"]
        if tries < 3:
            problems.append(f"{reason}: {tries} tries in {REFUSED_CALLS} calls, so the case shows nothing")
        # A call before the first region runs under the trace, because the scan has no region to read.
        if counts["walks"] > 0 or counts["traces"] > before or counts["line traces"] != 1:
            problems.append(f"{reason}: {tries} tries run {counts}")
        if outcome.name not in told or f"test_plan_start.py:{line_with(text)}" not in told:
            problems.append(f"{reason}: the refusal says {told}, and the line is {line_with(text)}")
    return problems


def judge_line() -> list[str]:
    """Let the first try of a refused region run other ops than the region, and read the line of the next refusal.

    The lines of that try tell nothing of the op, so none of them can stay for the region.
    """
    model, reason = Gate("host read").eval(), "host read"
    scan, tries = crucible_native._DispatchLib.replay_scan, []

    def scan_first(self: Any, *args: Any) -> Any:
        """Scan the region, and take the reason out of the forward of the first try."""
        found = scan(self, *args)
        if found.outcome is ReplayOutcome.HOST_READ:
            tries.append(found.op_index)
            model.reason = "" if len(tries) == 1 else reason
        return found

    with CrucibleNative() as ctx, torch.no_grad(), mock.patch.object(
            crucible_native._DispatchLib, "replay_scan", scan_first):
        ctx.enable_region_replay(model)
        source = torch.randn(4, WIDTH)
        for _ in range(REFUSED_CALLS):
            model(source)
            model.reason = reason
            ctx.flush()
        told, others = str(ctx.replay_refusal), ctx.replay_refusals["other ops"]
    line = line_with(REASONS[reason][1])
    if len(tries) < 2 or others == 0 or f"test_plan_start.py:{line}" not in told:
        return [f"after {len(tries)} tries and {others} with other ops, the refusal says {told}, and the line is {line}"]
    return []


def judge_other() -> list[str]:
    """Let a reason come and go, and count the replays before and after it."""
    problems = []
    for reason in REASONS:
        model, source = Gate("").eval(), torch.randn(4, WIDTH)
        with CrucibleNative() as ctx, torch.no_grad():
            ctx.enable_region_replay(model)
            call_model(ctx, model, source, WARM_CALLS)
            before = ctx.replay_outcomes[ReplayOutcome.DONE]
            model.reason = reason
            call_model(ctx, model, source, WARM_CALLS)
            model.reason = ""
            wanted = model.forward(source)
            between = ctx.replay_outcomes[ReplayOutcome.DONE]
            results = call_model(ctx, model, source, 4 * WARM_CALLS)
            after = ctx.replay_outcomes[ReplayOutcome.DONE]
        if before == 0 or after - between < WARM_CALLS:
            problems.append(f"{reason}: {before} replays before the reason, and {after - between} after it")
        if not all(torch.equal(result, wanted) for result in results):
            problems.append(f"{reason}: a call after the reason gives a wrong result")
    return problems


def judge_results() -> list[str]:
    """Compare the results of a refused model with the ones of a twin, and raise an error in a call of a refused region."""
    problems = []
    for reason in REASONS:
        model, twin = Gate(reason).eval(), Gate(reason).eval()
        with CrucibleNative() as ctx, torch.no_grad():
            ctx.enable_region_replay(model)
            source = torch.randn(4, WIDTH)
            for call in range(REFUSED_CALLS):
                # A mask gives one size for one source, so the third call runs the region of the two before.
                source = source if call < 3 else torch.randn(4, WIDTH)
                result = model(source)
                with ctx.unrecorded():
                    if not torch.equal(result, twin(source)) or not torch.equal(model.total, twin.total):
                        problems.append(f"{reason}: the call {call} gives a wrong result")
                        break
                if call == 1:
                    wait_for_regions(ctx, 1)
            ctx.flush()
            tried = ctx.prepare_outcomes[REASONS[reason][0]]
            kept, model.reason, errors = model.reason, "error", 0
            for _ in range(REFUSED_CALLS):
                try:
                    model(source)
                except ValueError as error:
                    errors += str(error) == "the forward stops" and error.__context__ is None
            model.reason = kept
        if tried == 0 or errors != REFUSED_CALLS:
            problems.append(f"{reason}: {tried} tries, and {errors} of {REFUSED_CALLS} errors come out as they are")
    return problems


class StopWalkError(Exception):
    """An error that a walk raises."""


def judge_collector() -> list[str]:
    """Read the state of the collector inside of a step and after each way out of it."""
    problems, inside = [], []

    def finish() -> int:
        """Keep the state of the collector, and give a number."""
        inside.append(gc.isenabled())
        return 7

    def fail() -> None:
        """Keep the state of the collector, and raise an error."""
        inside.append(gc.isenabled())
        raise StopWalkError

    def interrupt() -> None:
        """Keep the state of the collector, and get a signal.

        A shell with no job control starts a command in the background with this signal ignored, and Python then sets no
        handler.  So the step sets the one of Python itself.
        """
        inside.append(gc.isenabled())
        former = signal.signal(signal.SIGINT, signal.default_int_handler)
        try:
            signal.raise_signal(signal.SIGINT)
        finally:
            signal.signal(signal.SIGINT, former)

    ways: tuple[tuple[Callable[[], Any], type[BaseException] | None], ...] = (
        (finish, None), (fail, StopWalkError), (interrupt, KeyboardInterrupt))
    for (step, wanted), was_on in itertools.product(ways, (True, False)):
        (gc.enable if was_on else gc.disable)()
        raised = None
        try:
            run_uncollected(step)
        except (StopWalkError, KeyboardInterrupt) as error:
            raised = type(error)
        is_on = gc.isenabled()
        gc.enable()
        if inside.pop() or is_on != was_on or raised is not wanted:
            problems.append(f"{step.__name__} with a collector that was on: {was_on}: it is on after it: {is_on}, and the "
                            f"error is {raised}")
    return problems + judge_switch() + judge_young() + judge_walk() + judge_steps()


class Switch:
    """An object in a cycle whose finalizer turns the collector off."""

    def __init__(self) -> None:
        """Make the cycle."""
        self.me = self

    def __del__(self) -> None:
        """Turn the collector off."""
        gc.disable()


def judge_switch() -> list[str]:
    """Let a finalizer turn the collector off in the collection before a step and in the one after it."""
    problems = []

    def leave_garbage() -> list[list[Any]]:
        """Leave a cycle and enough objects for a collection."""
        Switch()
        return [[] for _ in range(gc.get_threshold()[0] + 1)]

    for name, step in (("before", lambda: None), ("after", leave_garbage)):
        gc.collect()
        gc.enable()
        if name == "before":
            Switch()
        kept = run_uncollected(step)
        if gc.isenabled():
            problems.append(f"a finalizer turns the collector off {name} the step, and it is on after it: {kept is None}")
        gc.enable()
    return problems


def judge_young() -> list[str]:
    """Let a step leave more objects than a collection waits for, and list the collections of it.

    One collection of the young objects comes before the step.  The counts then
    stand at their limits, so the next collection of Python alone would be a
    full one.
    """
    problems, seen, before = [], [], gc.get_threshold()

    def note(phase: str, info: dict[str, int]) -> None:
        """Keep the generation of a collection."""
        if phase == "start":
            seen.append(info["generation"])

    for was_on, count, wanted in ((True, 500, [0, 0]), (True, 40, [0, 0]), (True, 1, [0]), (False, 500, [])):
        gc.collect()
        gc.callbacks.append(note)
        try:
            gc.set_threshold(100, 1, 1)
            (gc.enable if was_on else gc.disable)()
            kept = run_uncollected(lambda count=count: [[] for _ in range(count)])
            found = list(seen)
        finally:
            gc.callbacks.remove(note)
            gc.set_threshold(*before)
            gc.enable()
        seen.clear()
        if found != wanted or len(kept) != count:
            problems.append(f"a step that leaves {count} objects, with a collector that was on: {was_on}, causes the "
                            f"collections {found}, and {wanted} is right")
    return problems


def judge_steps() -> list[str]:
    """Let a step after the traced forward leave more objects than a collection waits for, and list the collections from
    there to the end of the call.  The counts stand at their limits, so one that Python starts alone would be a full one."""
    seen: list[int | str] = []
    kept: list[list[list[Any]]] = []
    refusal_of, before = ReplayPins.refusal_of, gc.get_threshold()

    def leave_objects(*args: Any) -> Any:
        """Run the step, and leave the objects."""
        seen.append("step")
        kept.append([[] for _ in range(500)])
        return refusal_of(*args)

    def note(phase: str, info: dict[str, int]) -> None:
        """Keep the generation of a collection."""
        if phase == "start":
            seen.append(info["generation"])

    model, found = Gate("").eval(), []
    with CrucibleNative() as ctx, torch.no_grad(), mock.patch.object(ReplayPins, "refusal_of", leave_objects):
        ctx.enable_region_replay(model)
        for _ in range(WARM_CALLS):
            gc.callbacks.append(note)
            try:
                gc.set_threshold(100, 1, 1)
                model(torch.ones(4, WIDTH))
                found.append(list(seen))
            finally:
                gc.callbacks.remove(note)
                gc.set_threshold(*before)
            seen.clear()
            ctx.flush()
    after = [row[row.index("step") + 1:] for row in found if "step" in row]
    return [] if after and all(row == [0] for row in after) else [
        f"the collections after a step that leaves 500 objects are {after}, and one of the young objects is right"]


def judge_walk() -> list[str]:
    """Call a model whose walks, or whose steps after the traced forward, raise an error or none, with the collector on and
    off."""
    problems = []
    for step, is_failing, was_on in itertools.product(("__init__", "refusal_of"), (False, True), (False, True)):
        seen: list[bool] = []
        original = getattr(ReplayPins, step)

        def run_seen(*args: Any, seen: list[bool] = seen, is_failing: bool = is_failing,
                     original: Callable[..., Any] = original) -> Any:
            """Keep the state of the collector in a step, and run the step or stop it."""
            seen.append(gc.isenabled())
            if is_failing:
                raise StopWalkError
            return original(*args)

        model = Gate("").eval()
        with CrucibleNative() as ctx, torch.no_grad(), mock.patch.object(ReplayPins, step, run_seen):
            ctx.enable_region_replay(model)
            (gc.enable if was_on else gc.disable)()
            for _ in range(WARM_CALLS):
                # The code of this test raises the error, so it comes out as one of the program (is_error_of_session).
                with contextlib.suppress(StopWalkError):
                    model(torch.ones(4, WIDTH))
                ctx.flush()
            is_on = gc.isenabled()
            gc.enable()
        if not seen or any(seen) or is_on != was_on:
            problems.append(f"the step {step} that fails: {is_failing}, with a collector that was on: {was_on}: the steps see "
                            f"{seen}, and it is on after them: {is_on}")
    return problems


class Config:
    """A number of a program behind a name."""

    def __init__(self, scale: float) -> None:
        """Keep the number."""
        self.scale = scale


class SlotHolder:
    """An object with a configuration in a slot."""

    __slots__ = ("config",)


shared_config = Config(2.0)


def read_global(_model: "Held") -> float:
    """The number behind a global."""
    return shared_config.scale


def make_default_reader() -> Callable[["Held"], float]:
    """A function that reads the number behind a keyword default."""

    def read(_model: "Held", *, config: Config = Config(2.0)) -> float:  # noqa: B008 - the case writes this default
        """The number."""
        return config.scale

    return read


def make_cell_reader() -> tuple[Callable[["Held"], float], Callable[[], Config], Callable[[Config], None]]:
    """A function that reads the number behind a closure cell, with the read and the write of the cell."""
    config = Config(2.0)

    def read(_model: "Held") -> float:
        """The number."""
        return config.scale

    def get() -> Config:
        """The configuration."""
        return config

    def put(new: Config) -> None:
        """Give the cell another configuration."""
        nonlocal config
        config = new

    return read, get, put


def make_base_reader() -> tuple[Callable[["Held"], float], Callable[[], Config], Callable[[Config], None]]:
    """A function that reads the number behind a name of a base class, with the read of the name and with the write that
    gives the class another base."""

    def make_base(config: Config) -> type:
        """A base class with the name."""
        return type("Base", (), {"config": config})

    class Derived(make_base(Config(2.0))):  # type: ignore[misc]
        """A class with no name of its own."""

    def read(_model: "Held") -> float:
        """The number."""
        return Derived.config.scale

    def put(new: Config) -> None:
        """Give the class another base."""
        Derived.__bases__ = (make_base(new),)

    return read, lambda: Derived.config, put


# The module that a forward imports in each call, and the name that the case puts into a module of torch.
IMPORTED, OWN_NAME = "settings_of_the_program", "config_of_the_program"


def put_module(new: Config) -> None:
    """Put another module with a configuration into sys.modules."""
    module = types.ModuleType(IMPORTED)
    module.config = new  # type: ignore[attr-defined]
    sys.modules[IMPORTED] = module


def read_import(_model: "Held") -> float:
    """The number in a module that the function imports."""
    import settings_of_the_program  # type: ignore[import-not-found]
    return settings_of_the_program.config.scale


class Held(nn.Module):
    """A layer that multiplies by a number behind a name."""

    shared = Config(2.0)

    def __init__(self, read: Callable[["Held"], float], extra: int) -> None:
        """Make the layer, the names, and some more layers for a longer walk."""
        super().__init__()
        self.lin = nn.Linear(WIDTH, WIDTH)
        self.config, self.table, self.holder = Config(2.0), {"one": Config(2.0)}, SlotHolder()
        self.holder.config = Config(2.0)
        self.read = read
        self.extra = nn.ModuleList(nn.Linear(2, 2) for _ in range(extra))

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """The layer, times the number."""
        return torch.relu(self.lin(source)) * self.read(self)


class Meta(type):
    """The first metaclass of a class."""


def make_rate() -> Callable[[], float]:
    """A function that can keep a configuration beside its code."""

    def rate() -> float:
        """The number of the function itself."""
        return 1.0

    return rate


def make_owner() -> Any:
    """An object of a class whose static method gives the configuration."""
    return type("Owner", (), {"told": staticmethod(lambda: None)})()


# The names whose write gives no event of CPython: an object with such a name, the read of the configuration behind it, and the
# write.  A second __init__ of a property is none of them, because the interpreter keeps the former getter in the code that asks
# for it.
SILENT_WAYS: dict[str, tuple[Callable[[], Any], Callable[[Any], Config], Callable[[Any, Config], None]]] = {
    "annotations": (make_rate, lambda rate: rate.__annotations__["config"],
                    lambda rate, new: setattr(rate, "__annotations__", {"config": new})),
    "code of the annotations": (make_rate, lambda rate: rate.__annotations__["config"],
                                lambda rate, new: setattr(rate, "__annotate__", lambda _form: {"config": new})),
    "__dict__ of a function": (make_rate, lambda rate: rate.config, lambda rate, new: setattr(rate, "__dict__", {"config": new})),
    "__dict__ of a logger": (lambda: logging.Logger("held"), lambda logger: logger.config,
                             lambda logger, new: setattr(logger, "__dict__", {**vars(logger), "config": new})),
    "class of an object": (lambda: type("Thing", (), {"__slots__": ()})(), lambda thing: thing.config,
                           lambda thing, new: setattr(thing, "__class__", type("Thing", (), {"__slots__": (), "config": new}))),
    "class of a number": (
        lambda: type("Number", (int,), {"__slots__": ()})(1), lambda number: number.config,
        lambda number, new: setattr(number, "__class__", type("Number", (int,), {"__slots__": (), "config": new}))),
    "metaclass": (lambda: Meta("Kind", (), {}), lambda kind: kind.config,
                  lambda kind, new: setattr(kind, "__class__", type("Meta", (type,), {"config": new}))),
    "partial": (lambda: functools.partial(lambda config: config, None), lambda part: part(),
                lambda part, new: part.__setstate__((lambda config: config, (new,), {}, None))),
    "static method": (make_owner, lambda owner: owner.told(), lambda owner, new: vars(type(owner))["told"].__init__(lambda: new))}


def make_silent(kind: str) -> tuple[Held, Callable[[], Config], Callable[[Config], None]]:
    """make_held for a name of SILENT_WAYS."""
    make, get, put = SILENT_WAYS[kind]
    thing = make()
    model = Held(lambda model: get(model.thing).scale, 0).eval()
    model.thing = thing
    return model, lambda: get(thing), lambda new: put(thing, new)


def make_held(kind: str, extra: int = 0) -> tuple[Held, Callable[[], Config], Callable[[Config], None]]:
    """A model that reads its number behind one kind of name, with the read and the write of the object there.  No code of
    the model holds the write, because the pins would then watch more than the name."""
    if kind in SILENT_WAYS:
        return make_silent(kind)
    default, (cell, get_cell, put_cell) = make_default_reader(), make_cell_reader()
    base, get_base, put_base = make_base_reader()

    def read_default(_model: Held, config: Config = Config(2.0)) -> float:  # noqa: B008 - the case writes this default
        """The number behind a default."""
        return config.scale

    reads: dict[str, Callable[[Held], float]] = {
        "attribute": lambda model: model.config.scale, "dict": lambda model: model.table["one"].scale,
        "class attribute": lambda _model: Held.shared.scale, "global": read_global, "keyword default": default, "cell": cell,
        "slot": lambda model: model.holder.config.scale, "default": read_default, "base class": base, "import": read_import,
        "name of torch": lambda _model: nn.functional.config_of_the_program.scale}
    model = Held(reads[kind], extra).eval()
    ways: dict[str, tuple[Callable[[], Config], Callable[[Config], None]]] = {
        "attribute": (lambda: model.config, lambda new: setattr(model, "config", new)),
        "dict": (lambda: model.table["one"], lambda new: model.table.__setitem__("one", new)),
        "class attribute": (lambda: Held.shared, lambda new: setattr(Held, "shared", new)),
        "global": (lambda: shared_config, lambda new: globals().__setitem__("shared_config", new)),
        "keyword default": (lambda: default.__kwdefaults__["config"],
                            lambda new: default.__kwdefaults__.__setitem__("config", new)),
        "cell": (get_cell, put_cell),
        "slot": (lambda: model.holder.config, lambda new: setattr(model.holder, "config", new)),
        "default": (lambda: read_default.__defaults__[0], lambda new: setattr(read_default, "__defaults__", (new,))),
        "base class": (get_base, put_base), "import": (lambda: sys.modules[IMPORTED].config, put_module),
        "name of torch": (lambda: getattr(nn.functional, OWN_NAME), lambda new: setattr(nn.functional, OWN_NAME, new))}
    return model, *ways[kind]


HELD_KINDS = ("attribute", "dict", "class attribute", "global", "keyword default", "cell", "slot")
# The names whose writes only an event tells, because no compare after the forward reads them.
HEARD_KINDS = ("default", "base class", "import", "name of torch")
SILENT_KINDS = tuple(SILENT_WAYS)
# The points of a try where the case writes.  One process can open some 500 sessions, because each one takes two of the 1000
# version tags that CPython gives to torch.Tensor.
POINTS = 40


def try_with_write(kind: str, point: int | None, is_inside: bool = False) -> tuple[int, int, bool, bool]:
    """Make a plan, and give the name an equal new object at one point of the call that makes it.  Then change the number
    of the new object.

    Args:
        kind: The name (Held)
        point: The number of the point, or None for no write
        is_inside: True for the instructions of the forward as the points, and False for the function starts of the call

    Returns:
        The points of the call, the replays after it, whether the plan came from this call, and whether the call after
        the change gives the new number
    """
    (model, get, put), source = make_held(kind), torch.randn(4, WIDTH)
    put(Config(2.0))
    monitoring, points = sys.monitoring, [0]
    tool, forward = monitoring.OPTIMIZER_ID, Held.forward.__code__
    event = monitoring.events.INSTRUCTION if is_inside else monitoring.events.PY_START

    def note_point(_code: Any, _offset: int) -> None:
        """Count a point, and write at the wanted one."""
        points[0] += 1
        if points[0] == point:
            put(Config(2.0))

    def set_events(wanted: int) -> None:
        """Turn the events of the points on, or off with 0."""
        if is_inside:
            monitoring.set_local_events(tool, forward, wanted)
        else:
            monitoring.set_events(tool, wanted)

    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        # Two calls give the region, and the next one is the try.
        call_model(ctx, model, source, 2)
        wait_for_regions(ctx, 1)
        tries = ctx.prepare_outcomes[ReplayOutcome.DONE]
        monitoring.use_tool_id(tool, "writes in a try")
        try:
            monitoring.register_callback(tool, event, note_point)
            set_events(event)
            model(source)
            set_events(0)
        finally:
            monitoring.free_tool_id(tool)
        has_plan = tries == 0 and ctx.prepare_outcomes[ReplayOutcome.DONE] == 1
        call_model(ctx, model, source, WARM_CALLS)
        replays = ctx.replay_outcomes[ReplayOutcome.DONE]
        get().scale = 7.0
        result = model(source)
        with ctx.unrecorded():
            is_right = torch.equal(result, torch.relu(model.lin(source)) * 7.0)
    return points[0], replays, has_plan, is_right


def judge_gap(kinds: tuple[str, ...] = HELD_KINDS) -> list[str]:
    """Write at many points of the call that makes a plan, as a finalizer or another thread does.

    The pins would hold the former object, and the replay would give the former
    number after a change of the new one.
    """
    problems = []
    for kind in kinds:
        # The first try of a process fills tables, so the second one tells the count.
        try_with_write(kind, None)
        count, replays, has_plan, is_right = try_with_write(kind, None)
        if not has_plan or not replays or not is_right:
            problems.append(f"{kind}: with no write the call gives a plan: {has_plan}, {replays} calls replay, and the call "
                            f"after the change is right: {is_right}")
        points = sorted({*range(1, count, max(1, count // POINTS)), count - 1})
        found = [try_with_write(kind, point) for point in points]
        wrong = [point for point, (*_, is_right) in zip(points, found) if not is_right]
        replayed = sum(replays > 0 for _, replays, *_ in found)
        if wrong or replayed < len(points) * 3 // 4:
            problems.append(f"{kind}: a write at the starts {wrong} of {count} gives a wrong number after it, and "
                            f"{replayed} of {len(points)} models replay")
    return problems


def judge_inside(kinds: tuple[str, ...], needs_replays: bool) -> list[str]:
    """Write at each instruction of the traced forward, as a signal handler, a finalizer or another thread does.

    Args:
        kinds: The names (Held)
        needs_replays: True when a write inside of the forward costs a program one try, and no replay after it
    """
    problems = []
    for kind in kinds:
        make_held(kind)[2](Config(2.0))
        try_with_write(kind, None, is_inside=True)
        count, replays, has_plan, is_right = try_with_write(kind, None, is_inside=True)
        if count < 10 or not has_plan or not replays or not is_right:
            problems.append(f"{kind}: with no write the call of {count} instructions gives a plan: {has_plan}, {replays} calls "
                            f"replay, and the call after the change is right: {is_right}")
        found = [try_with_write(kind, point, is_inside=True) for point in range(1, count + 1)]
        wrong = [point for point, (*_, is_right) in enumerate(found, 1) if not is_right]
        silent = [point for point, (_, replays, *_) in enumerate(found, 1) if not replays]
        if wrong or (needs_replays and silent):
            problems.append(f"{kind}: a write at the instructions {wrong} of {count} gives a wrong number after it, and one at "
                            f"{silent} leaves no replay")
    return problems


class Rectified(nn.Module):
    """A layer whose function only the code of torch names."""

    def __init__(self) -> None:
        """Make the layer."""
        super().__init__()
        self.lin, self.act = nn.Linear(WIDTH, WIDTH), nn.ReLU()

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """The function of the layer."""
        return self.act(self.lin(source)) * 2.0


def call_with_swap(point: int | None) -> tuple[int, int, bool]:
    """Give torch another function under the name relu at one instruction of the call that makes a plan: of the forward of
    the model or of torch.nn.functional.relu.  Give the instructions, the replays after it, and whether each result is the
    one of the forward and no follow found a plan with the former function."""
    model, source, original = Rectified().eval(), 20.0 * torch.randn(4, WIDTH), torch.relu
    monitoring, points, is_right = sys.monitoring, [0], True
    tool, event = monitoring.OPTIMIZER_ID, monitoring.events.INSTRUCTION
    codes = Rectified.forward.__code__, nn.functional.relu.__code__

    def note_point(_code: Any, _offset: int) -> None:
        """Count an instruction, and write at the wanted one."""
        points[0] += 1
        if points[0] == point:
            torch.relu = torch._C._nn.relu6

    try:
        with CrucibleNative() as ctx, torch.no_grad():
            ctx.enable_region_replay(model)
            call_model(ctx, model, source, 2)
            wait_for_regions(ctx, 1)
            monitoring.use_tool_id(tool, "writes in a try")
            try:
                monitoring.register_callback(tool, event, note_point)
                for code in codes:
                    monitoring.set_local_events(tool, code, event)
                model(source)
                for code in codes:
                    monitoring.set_local_events(tool, code, 0)
            finally:
                monitoring.free_tool_id(tool)
            for _ in range(WARM_CALLS):
                result = model(source)
                ctx.flush()
                with ctx.unrecorded():
                    is_right &= torch.equal(result, nn.functional.relu(model.lin(source)) * 2.0)
            return points[0], ctx.replay_outcomes[ReplayOutcome.DONE], is_right and not ctx.follow_counts["follow_divergences"]
    finally:
        torch.relu = original


def judge_library() -> list[str]:
    """Write a name of a module of torch that only code of torch reads, at each instruction of the traced forward."""
    call_with_swap(None)
    count, replays, is_right = call_with_swap(None)
    found = [call_with_swap(point) for point in range(1, count + 1)]
    wrong = [point for point, (*_, is_right) in enumerate(found, 1) if not is_right]
    silent = [point for point, (_, replays, _) in enumerate(found, 1) if not replays]
    return [] if replays and is_right and not wrong and not silent else [
        f"with no write {replays} calls replay, and each result is right: {is_right}.  A write at the instructions {wrong} of "
        f"{count} leaves a plan with the former function, and one at {silent} leaves no replay"]


def judge_replaced() -> list[str]:
    """Give the name of a model that replays another object, and look at the next call."""
    problems = []
    for kind in HELD_KINDS + HEARD_KINDS + SILENT_KINDS:
        (model, _, put), source = make_held(kind), torch.randn(4, WIDTH)
        put(Config(2.0))
        with CrucibleNative() as ctx, torch.no_grad():
            ctx.enable_region_replay(model)
            call_model(ctx, model, source, WARM_CALLS)
            replays = ctx.replay_outcomes[ReplayOutcome.DONE]
            put(Config(7.0))
            result = model(source)
            with ctx.unrecorded():
                is_right = torch.equal(result, torch.relu(model.lin(source)) * 7.0)
        put(Config(2.0))
        if not replays or not is_right:
            problems.append(f"{kind}: {replays} calls replay, and the call after a write of the name is right: {is_right}: "
                            f"{ctx.replay_refusal}, {dict(ctx.replay_refusals)}")
    return problems


class Restorer:
    """An object in a cycle whose finalizer gives a model another configuration, as a patch that undoes itself does."""

    def __init__(self, put: Callable[[Config], None]) -> None:
        """Make the cycle."""
        self.put, self.me = put, self

    def __del__(self) -> None:
        """Write the new configuration."""
        self.put(Config(2.0))


def judge_finalizer() -> list[str]:
    """Leave a cycle whose finalizer writes the state before each call, for a model whose walk makes a collection due."""
    problems = []
    for kind in ("attribute", "dict"):
        wrong = replays = 0
        for _ in range(6):
            (model, get, put), source = make_held(kind, extra=100), torch.randn(4, WIDTH)
            with CrucibleNative() as ctx, torch.no_grad():
                ctx.enable_region_replay(model)
                for _ in range(WARM_CALLS):
                    if ctx.prepare_outcomes[ReplayOutcome.DONE] > 0:
                        break
                    gc.collect()
                    Restorer(put)
                    model(source)
                    ctx.flush()
                call_model(ctx, model, source, WARM_CALLS)
                replays += ctx.replay_outcomes[ReplayOutcome.DONE]
                get().scale = 7.0
                result = model(source)
                with ctx.unrecorded():
                    wrong += not torch.equal(result, torch.relu(model.lin(source)) * 7.0)
        if wrong or not replays:
            problems.append(f"{kind}: {wrong} of 6 models give the former number, and {replays} calls replay")
    return problems


def judge_log() -> list[str]:
    """Open two logs of the replay module, and write watched and other objects before, between and after them."""
    problems, first, second = [], [], []

    class Watched:
        """A class of the program."""

    def compute(value: int = 1) -> int:
        """A function of the program."""
        return value

    table, other = {"one": 1}, {"one": 1}
    with CrucibleNative() as ctx:
        module = ctx._dispatch.replay_module()
        module.listen(table)
        table["one"] = 2
        module.begin_log(first)
        for holder in (table, Watched, table):
            module.listen(holder)
        table["two"] = other["two"] = 3
        table["two"] = 4
        module.begin_log(second)
        Watched.size = 5
        compute.__defaults__ = (2,)
        module.end_log(first)
        module.end_log(first)
        table.clear()
        writer = NotImplemented, threading.get_ident(), judge_log.__code__
        wanted = [(table, "two", *writer), (Watched, None, *writer), (compute, None, *writer)]
        if first != wanted or second != [*wanted[1:], (table, None, *writer)]:
            problems.append(f"the logs hold {first} and {second}")
        for step in range(2 * module.MOST_EVENTS):
            table[step] = step
        if len(second) != module.MOST_EVENTS:
            problems.append(f"a log holds {len(second)} events, and {module.MOST_EVENTS} is the most")
        module.end_log(second)
        third: list[Any] = []
        module.begin_log(third)
        table["late"] = Watched.late = 6
        module.end_log(third)
        if third:
            problems.append(f"a log hears {third} from the listeners of an earlier one")
        problems += judge_writers(module)
        for name, wrong in (("begin_log", ()), ("listen", 1), ("listen_to_modules", 1), ("listen_to_modules", [])):
            module.begin_log(third)
            try:
                getattr(module, name)(wrong)
                problems.append(f"{name} takes {wrong}")
            except (TypeError, ValueError):
                pass
            module.end_log(third)
    return problems + judge_shared_watch()


def judge_writers(module: Any) -> list[str]:
    """Write names of a module inside of a forward of a log, and look at the events that count: each one of the program, of a
    finalizer and of another thread, and of a library one with another value at the end.  The writes of the recorder of the
    session count never."""
    names = types.ModuleType("names_of_a_log")
    sys.modules["names_of_a_log"] = names

    def write() -> None:
        """Give each name another value, and make a name."""
        names.kept = names.taken = names.made = 3  # type: ignore[attr-defined]

    def take_back() -> None:
        """Take one name back, and remove the new one."""
        names.taken = 2  # type: ignore[attr-defined]
        del names.made

    def write_again() -> None:
        """Give one name a third value."""
        names.taken = 4  # type: ignore[attr-defined]

    def give_to_library(function: Callable[[], None]) -> Callable[[], None]:
        """The same function with a file of torch."""
        code = function.__code__.replace(co_filename=torch.__file__)
        return types.FunctionType(code, globals(), function.__name__, None, function.__closure__)

    def finalize(*values: int) -> None:
        """Let the end of an object give the name each value, one after the other, with no code of the program."""
        for value in values:
            weakref.finalize(Config(1.0), setattr, names, "taken", value)

    def run_in_thread(function: Callable[[], None]) -> None:
        """Run a function in another thread."""
        thread = threading.Thread(target=function)
        thread.start()
        thread.join()

    library_write, library_take_back = give_to_library(write), give_to_library(take_back)
    each = ["kept", "taken", "made"]
    ways: dict[str, tuple[list[Callable[[], None]], list[str]]] = {
        "the program": ([write, take_back], [*each, "taken", "made"]),
        "a library": ([library_write, library_take_back], ["kept"]),
        "a library in another thread": ([lambda: run_in_thread(library_write), lambda: run_in_thread(library_take_back)],
                                        [*each, "taken", "made"]),
        "a program inside of a library": ([library_write, write_again, library_take_back], ["kept", "taken", "taken", "taken"]),
        "two finalizers": ([lambda: finalize(3, 2)], ["taken"])}
    problems = []
    for place, (steps, wanted) in ways.items():
        names.kept, names.taken = 1, 2  # type: ignore[attr-defined]
        log, recorder = StateLog(module), NameRecorder()
        log.begin()
        has_recorder = recorder.install()
        log.begin_forward()
        for step in steps:
            step()
        log.end_forward()
        recorder.remove()
        has_each = log.end()
        found = [key for holder, key, *_ in log.writes() if holder is vars(names) or holder is vars(builtins)]
        if not has_each or not has_recorder or not log.after or found != wanted:
            problems.append(f"the writes of {place} that count are {found}, and {wanted} is right")
    del sys.modules["names_of_a_log"]
    return problems


class Choice:
    """The name of an entry of torch.nn.functional."""

    def __init__(self, name: str) -> None:
        """Keep the name."""
        self.name = name


USUAL_CHOICE, OTHER_CHOICE = Choice("one_of_the_program"), Choice("two_of_the_program")
choice_of_the_program = USUAL_CHOICE


class ChoiceWriter:
    """An object whose finalizer makes a choice for the program."""

    def __init__(self, choice: Choice) -> None:
        """Keep the choice."""
        self.choice = choice

    def __del__(self) -> None:
        """Write the choice."""
        globals()["choice_of_the_program"] = self.choice


def read_choice(_model: Held) -> float:
    """The number of the entry that the program chose."""
    return getattr(nn.functional, choice_of_the_program.name)


def try_with_two_writes(first: int, second: int) -> tuple[int, int, bool, bool]:
    """Let a finalizer make another choice at one instruction of the traced forward, and let a second one take it back.  Then
    change the number of the usual entry.

    Args:
        first: The number of the instruction of the other choice, or 0 for no write
        second: The number of the instruction that takes it back

    Returns:
        The instructions of the forward, the replays after it, whether the forward read the other entry and whether the call
        after the change gives the new number
    """
    for choice in (USUAL_CHOICE, OTHER_CHOICE):
        setattr(nn.functional, choice.name, 2.0)
    model, source, read = Held(read_choice, 0).eval(), torch.randn(4, WIDTH), []
    writers: dict[int, ChoiceWriter | None] = {first: ChoiceWriter(OTHER_CHOICE), second: ChoiceWriter(USUAL_CHOICE)} if first else {}
    monitoring, points = sys.monitoring, [0]
    tool, events, forward = monitoring.OPTIMIZER_ID, monitoring.events, Held.forward.__code__

    def note_point(_code: Any, _offset: int) -> None:
        """Count an instruction, and end the finalizer of the wanted one."""
        points[0] += 1
        writers.pop(points[0], None)

    def note_read(_code: Any, _offset: int) -> None:
        """Keep the choice at the start of the read."""
        read.append(choice_of_the_program)

    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        # Two calls give the region, and the next one is the try.
        call_model(ctx, model, source, 2)
        wait_for_regions(ctx, 1)
        monitoring.use_tool_id(tool, "writes in a try")
        try:
            monitoring.register_callback(tool, events.INSTRUCTION, note_point)
            monitoring.register_callback(tool, events.PY_START, note_read)
            monitoring.set_local_events(tool, forward, events.INSTRUCTION)
            monitoring.set_local_events(tool, read_choice.__code__, events.PY_START)
            model(source)
            for code in (forward, read_choice.__code__):
                monitoring.set_local_events(tool, code, 0)
        finally:
            monitoring.free_tool_id(tool)
        call_model(ctx, model, source, WARM_CALLS)
        replays = ctx.replay_outcomes[ReplayOutcome.DONE]
        setattr(nn.functional, USUAL_CHOICE.name, 7.0)
        result = model(source)
        with ctx.unrecorded():
            is_right = torch.equal(result, torch.relu(model.lin(source)) * 7.0)
    for choice in (USUAL_CHOICE, OTHER_CHOICE):
        delattr(nn.functional, choice.name)
    return points[0], replays, OTHER_CHOICE in read, is_right


def judge_taken_back() -> list[str]:
    """Let two finalizers write a name inside of the traced forward, at each pair of instructions, so the name holds its
    former object at the end.  Between them the forward can read another entry, and the watch of the usual one must hold."""
    # The first try of a process fills tables, so the second one tells the count.
    try_with_two_writes(0, 0)
    count, replays, _, is_right = try_with_two_writes(0, 0)
    found = {pair: try_with_two_writes(*pair) for pair in itertools.combinations(range(1, count + 1), 2)}
    wrong = [pair for pair, (*_, is_right) in found.items() if not is_right]
    silent = [pair for pair, (_, replays, *_) in found.items() if not replays]
    has_other = any(reads_other for *_, reads_other, _ in found.values())
    return [] if replays and is_right and has_other and not wrong and not silent else [
        f"with no write {replays} calls replay, and the call after the change is right: {is_right}.  A pair of writes lets the "
        f"forward read the other entry: {has_other}.  The pairs {wrong} of {count} instructions leave a plan with no watch of "
        f"the usual entry, and the pairs {silent} leave no replay"]


def judge_shared_watch() -> list[str]:
    """End a log that listens to the state of a plan, and end a plan while a log listens to its state."""
    problems, source = [], torch.randn(4, WIDTH)
    for ends_plan in (False, True):
        (model, *_), log = make_held("attribute"), []
        with CrucibleNative() as ctx, torch.no_grad():
            module = ctx._dispatch.replay_module()
            ctx.enable_region_replay(model)
            call_model(ctx, model, source, WARM_CALLS)
            stale = ctx.replay_counts()["stale_calls"]
            module.begin_log(log)
            module.listen(model.config.__dict__)
            if ends_plan:
                ctx.disable_region_replay(model)
                model.config.scale = 3.0
            module.end_log(log)
            model.config.scale = 4.0
            result = model(source)
            stale = ctx.replay_counts()["stale_calls"] - stale
            with ctx.unrecorded():
                is_right = torch.equal(result, torch.relu(model.lin(source)) * 4.0)
        if not is_right or bool(log) != ends_plan or bool(stale) == ends_plan:
            problems.append(f"with an end of the plan inside of the log: {ends_plan}, the log holds {log}, {stale} calls find "
                            f"a stale plan, and the result is right: {is_right}")
    return problems


def judge_memory() -> list[str]:
    """Walk a model with the collector off, and compare the peak of the memory with what the pins hold after it."""
    problems = []
    layer = nn.TransformerEncoderLayer(WIDTH, 2, WIDTH, batch_first=True)
    model = nn.Sequential(nn.TransformerEncoder(layer, 4, enable_nested_tensor=False), Gate("")).eval()
    walk = functools.partial(ReplayPins, model, frozenset())
    # The first walk fills the tables of the process.
    run_uncollected(walk)
    gc.collect()
    tracemalloc.start()
    try:
        before = tracemalloc.get_traced_memory()[0]
        pins = run_uncollected(walk)
        held, peak = (value - before for value in tracemalloc.get_traced_memory())
        garbage = gc.collect()
        freed = held - (tracemalloc.get_traced_memory()[0] - before)
    finally:
        tracemalloc.stop()
    print(f"  a walk of {len(pins.bound)} tensors holds {held >> 10} KB after it, {peak >> 10} KB at its peak, and leaves "
          f"{freed >> 10} KB in {garbage} objects to the collector", flush=True)
    if peak > 32 << 20 or freed > held // 4:
        problems.append(f"a walk takes {peak >> 10} KB, and {freed >> 10} KB of its {held >> 10} KB wait for the collector")
    return problems


class Marked(torch.Tensor):
    """A subclass of a tensor."""


def make_pairs() -> dict[str, tuple[torch.Tensor, torch.Tensor, bool | None]]:
    """Pairs of tensors by a name, each with what same_bytes gives: None for a pair that it does not judge."""
    base = torch.arange(24, dtype=torch.float32).reshape(4, 6)
    nan = torch.tensor([1.0, float("nan")])
    other_nan = torch.tensor([0x3F800000, 0x7FC00001], dtype=torch.int32).view(torch.float32)
    wave = torch.complex(base, -base)
    quantized = torch.quantize_per_tensor(base, 0.5, 0, torch.qint8)
    pairs: dict[str, tuple[torch.Tensor, torch.Tensor, bool | None]] = {
        "NaN and the same NaN": (nan, nan.clone(), True),
        "NaN and another NaN": (nan, other_nan, False),
        "the two zeros": (torch.zeros(3), -torch.zeros(3), False),
        "an alias": (base, base.view(4, 6), True),
        "the object itself": (nan, nan, True),
        "two rows of one storage": (base[1], base[1:2].reshape(6), True),
        "other rows of one storage": (base[1], base[2], False),
        "a view with steps": (base.t(), base.t().clone(), None),
        "a view with steps and other values": (base.t(), base.t() + 1.0, None),
        "an expanded view": (base[:1].expand(4, 6), base[:1].expand(4, 6).clone(), None),
        "a last value that differs": (base, torch.cat([base.reshape(-1)[:-1], torch.tensor([7.0])]).reshape(4, 6), False),
        "another shape": (base, base.reshape(6, 4), False),
        "another count": (base, base[:3], False),
        "another type of the same size": (base, base.view(torch.int32), False),
        "another type of another size": (base, base.double(), False),
        "no element": (torch.empty(0), torch.empty(0), True),
        "no element and another shape": (torch.empty(0, 3), torch.empty(3, 0), False),
        "one number": (torch.tensor(2.5), torch.tensor(2.5), True),
        "a conjugate view": (wave.conj(), wave.conj().resolve_conj(), None),
        "a negative view": (wave.conj().imag, wave.conj().imag.resolve_neg(), None),
        "complex numbers": (wave, wave.clone(), True),
        "a parameter": (nn.Parameter(base.clone()), base, True),
        "a subclass": (base.as_subclass(Marked), base, None),
        "sparse": (base.to_sparse(), base.to_sparse(), None),
        "quantized": (quantized, quantized.clone(), None),
        "a tensor with no memory": (torch.empty(4, device="meta"), torch.empty(4, device="meta"), None),
    }
    for kind in (torch.bool, torch.uint8, torch.int8, torch.int16, torch.int32, torch.int64, torch.uint16, torch.uint32,
                 torch.uint64, torch.float16, torch.bfloat16, torch.float32, torch.float64, torch.complex64,
                 torch.complex128):
        values = torch.arange(1, 40).to(kind)
        changed = values.clone()
        changed[38] = 0
        pairs[f"equal values of {kind}"] = (values, values.clone(), True)
        pairs[f"other values of {kind}"] = (values, changed, False)
    return pairs


def judge_compare() -> list[str]:
    """Compare same_bytes with the wanted answer and with same_bits, in both orders of a pair."""
    problems = []
    with CrucibleNative() as ctx:
        same_bytes = ctx._dispatch.replay_module().same_bytes
        with ctx.unrecorded():
            for name, (left, right, wanted) in make_pairs().items():
                for one, other in ((left, right), (right, left)):
                    given = same_bytes(one, other)
                    if given is not wanted:
                        problems.append(f"{name}: same_bytes gives {given}, and {wanted} is right")
                    if wanted is not None and same_bits(one, other) is not wanted:
                        problems.append(f"{name}: same_bits gives another answer than {wanted}")
                    if name not in ("sparse", "quantized", "a tensor with no memory") and same_bits(
                            one, other, same_bytes) is not same_bits(one, other):
                        problems.append(f"{name}: same_bits gives another answer with same_bytes")
            short = torch.ones(1 << 16)
            short.untyped_storage().resize_(0)
            if same_bytes(short, torch.ones(1 << 16)) is not False or same_bytes(short, short) is not False:
                problems.append("a tensor whose storage holds no byte is equal to another one")
        for wrong in ((), (short,), (short, short, short)):
            try:
                same_bytes(*wrong)
                problems.append(f"same_bytes takes {len(wrong)} arguments")
            except TypeError:
                pass
        if same_bytes(1, short) is not None:
            problems.append("same_bytes judges a number")
    return problems


CASES: dict[str, Callable[[], list[str]]] = {
    "scan": judge_scan,
    "line": judge_line,
    "other": judge_other,
    "results": judge_results,
    "collector": judge_collector,
    "gap": judge_gap,
    "silent": functools.partial(judge_gap, SILENT_KINDS),
    "forward": functools.partial(judge_inside, HELD_KINDS + SILENT_KINDS, needs_replays=False),
    "heard": functools.partial(judge_inside, HEARD_KINDS, needs_replays=True),
    "library": judge_library,
    "taken back": judge_taken_back,
    "replaced": judge_replaced,
    "finalizer": judge_finalizer,
    "log": judge_log,
    "memory": judge_memory,
    "compare": judge_compare,
}


def main(names: list[str]) -> int:
    """Run the named cases, or each one (run_cases)."""
    torch.set_num_threads(1)
    return run_cases("test_plan_start", CASES, names)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

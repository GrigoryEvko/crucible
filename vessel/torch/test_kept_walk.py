#!/usr/bin/env python3
"""The walk of the pins lives on between the tries of a plan, and no plan comes of a state that changed there.

A try that gives no plan keeps its walk for the next one, and a walk with many steps takes
more than one call (KeptWalk of crucible_native.py).  Most of the cases give a
walk few steps for one call, so a small model has the tries of a large one.

    same        a walk in many parts that learns in some forwards what the program reads finds
                what one new walk with the same knowledge finds, for a part of the programs of
                test_late_writes.py
    writes      a write at any point from the first try to the plan, by an attribute, a dict,
                a class, a global, a default, a cell or a slot, leaves no plan with the former
                object: a later change of the new one shows in the next call
    silent      the same for nine writes with no event of CPython, such as a new __dict__ of a
                function or a new class of an object
    fields      each field that a program can write on a value of a class of C that the walk
                follows ends the kept walk, or the walk does not read it
    unheld      a read of a field whose later write nothing tells keeps no walk, and the model
                gets its plan
    lost        a program that writes the state after each call loses each walk, and it gets a
                plan as soon as it stops
    later       only the first plan of a model comes of a walk in parts: a program that writes
                the state or changes the size of its input each few calls gets each later plan
                in one call
    imports     an import between two tries ends the walk only when the forward reads the name
    refused    the calls that walk a part of the state take no call from the try of a refused
                input, so a long walk brings the plan in one try
    calls      no model gets its first plan later than with a walk that starts again in each try
    count      the early count of the functions of a large model finds no more than its walk
    door       a second read of an object gives the answer of the first one, a walk that starts
                again after a too large one finds what it finds alone, and the log hears each
                dict that the plan watches
    owners     the pins name the dict that a forward wrote, also the one of a function
    layers     a write of the layers in the middle of a try, as of another thread, and a forward
                that gives an object with slots another class are no defect of the session
    steps      no call walks more steps than its bound, and a call with a trace walks few
    ends        the kept walk of a model ends with the model, with its wrap and with the
                session, and the process then holds no plan and no watch of it
    places      a process whose places are all taken keeps no walk, and it goes on
    waiting     the end of a plan can run code of the program, and a plan that this code opens
                at the place of the ended one stays
    module      keep and holds of the replay module: a write, another content of a cell and a
                name that does not count, and what the two refuse

Usage:
    python test_kept_walk.py [CASE ...]

Exit 0 when each case passes, 1 otherwise.
"""

from __future__ import annotations

import collections
import contextlib
import copy
import functools
import gc
import logging
import sys
import threading
import time
import types
import weakref
from collections.abc import Callable, Iterator
from pathlib import Path
from typing import Any, NamedTuple
from unittest import mock

import torch
from torch import nn
from torch.utils import _pytree

sys.path.insert(0, str(Path(__file__).resolve().parent))

import crucible_native
import replay_pins
import test_late_writes
from case_runner import run_cases
from crucible_native import CrucibleNative, KeptWalk, ReplayOutcome, ReplayPins
from replay_pins import Told
from test_plan_start import HELD_KINDS, SILENT_KINDS, WARM_CALLS, WIDTH, Config, Held, Meta, SlotHolder, make_held

# The steps of one call in these cases.  A step of the walk can count more, so the parts differ in their size.
FEW_STEPS = 6
# One program of so many of test_late_writes.py gives a case of "same".
PROGRAMS_OF_ONE = 12
# The points of the tries of one model where a case writes.
POINTS = 40
# The calls that give a model of these cases its plan.
MOST_CALLS = 120


@contextlib.contextmanager
def walk_in_parts(steps: int = FEW_STEPS) -> Iterator[None]:
    """Give each model a walk of the code that ran, with few steps for one call and with as many calls as it needs."""
    note_first_forward = KeptWalk.note_first_forward

    def spare_calls(kept: KeptWalk, *args: Any) -> None:
        """Take the first forward, and give the walk many calls with no trace."""
        note_first_forward(kept, *args)
        kept.spare_calls = MOST_CALLS

    with mock.patch.object(replay_pins, "_MOST_FUNCTIONS", -1), mock.patch.object(
            crucible_native, "STEPS_OF_CALL", steps), mock.patch.object(replay_pins, "STEPS_BESIDE_TRACE", steps), mock.patch.object(
            KeptWalk, "note_first_forward", spare_calls):
        yield


def facts_of(walk: Any) -> dict[str, Any]:
    """What a walk found, with no order and with no place, which name the way that the walk took first."""
    return {
        "dicts": set(walk.dicts), "types": set(walk.types), "functions": set(walk.functions), "codes": walk.codes,
        "names": walk.names, "namespaces": walk.namespaces, "libraries": set(walk.libraries), "tensors": set(walk.tensors),
        "globals": {key: frozenset(names) for key, (_, names) in walk.globals.items()},
        "objects": {key: (id(pin.cls), id(pin.namespace)) for key, pin in walk.objects.items()},
        "cells": {(id(cell), id(content)) for _, cell, content in walk.cells},
        "references": {key: id(content) for key, (_, _, content) in walk.door.references.items()},
        "taken functions": set(walk.door.functions), "taken lists": set(walk.door.lists), "seen": set(walk.door.seen),
        "lists": {key: frozenset(held.readers) for key, held in walk.lists.items()},
        "slots": {key: frozenset(held.readers) for key, held in walk.slots.items()},
        "memos": set(walk.memos), "loggers": set(walk.loggers), "unwatched": {state.reader for state in walk.unwatched},
        "readers": walk.readers, "getters": set(walk.getters),
        "flags": (walk.has_space, walk.computes_names, walk.has_whole_read, walk.reads_namespaces, walk.door.has_unheld)}


def judge_same_walk(name: str) -> tuple[list[str], int]:
    """Run a program up to its plan or its refusal, and compare the last walk with a new one of the same knowledge.

    Returns:
        The problems, and the most calls that one walk took
    """
    space = test_late_writes.make_space(test_late_writes.CASES[name])
    model, problems, calls = space["model"], [], [0]
    judge, take_steps = ReplayPins.refusal_of, ReplayPins._take_steps
    told: dict[int, Told] = {}

    def take(pins: ReplayPins, known: Told, most: int | None) -> None:
        """Keep what a walk knows, and count its calls."""
        calls[0] = calls[0] + 1 if id(pins) in told else 1
        told[id(pins)] = known
        take_steps(pins, known, most)

    def compare(pins: ReplayPins, *args: Any) -> Any:
        """Walk again in one part, and compare what the two found, before the judge of the forward."""
        most = calls[0]
        again = ReplayPins(model, pins.session_hooks, told[id(pins)])
        calls[0] = most
        ours, others = facts_of(pins._walk), facts_of(again._walk)
        problems.extend(f"{name}: the {field} of a walk in {most} calls are other ones than those of one walk: "
                        f"{len(ours[field]) if hasattr(ours[field], '__len__') else ours[field]} and "
                        f"{len(others[field]) if hasattr(others[field], '__len__') else others[field]}"
                        for field in ours if ours[field] != others[field])
        found.append(most)
        return judge(pins, *args)

    found: list[int] = []
    with walk_in_parts(), mock.patch.object(ReplayPins, "_take_steps", take), mock.patch.object(
            ReplayPins, "refusal_of", compare), CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        for _ in range(MOST_CALLS):
            model(torch.rand(4, test_late_writes.WIDTH))
            ctx.flush()
            if found:
                break
    # The undo of a program takes its change back.
    space["change"]()
    space["undo"]()
    return problems, max(found, default=0)


def judge_same() -> list[str]:
    """Compare the walks of some programs (judge_same_walk)."""
    names = list(test_late_writes.CASES)[::PROGRAMS_OF_ONE]
    results = [judge_same_walk(name) for name in names]
    problems = [problem for found, _ in results for problem in found]
    in_parts = sum(calls > 2 for _, calls in results)
    if in_parts < len(names) // 2:
        problems.append(f"the walks of {in_parts} of {len(names)} programs take more than two calls")
    return problems


class Followed(NamedTuple):
    """What the calls of a model gave: the function starts and the tries up to its plan, the replays after them, whether the
    call after the change gives the new number, and the text of the last refusal, or None."""

    starts: int
    tries: int
    replays: int
    is_right: bool
    refusal: str | None


def follow_with_write(kind: str, point: int | None = None, after: int | None = None) -> Followed:
    """Give a model its plan in many calls, and give the name an equal new object at one function start from the first try
    on, or after one try.  Then change the number of the new object.

    Args:
        kind: The name (make_held)
        point: The number of the function start, or None for no such write
        after: The number of the try before the write, or None for no such write
    """
    (model, get, put), source = make_held(kind), torch.randn(4, WIDTH)
    put(Config(2.0))
    monitoring, starts = sys.monitoring, [0]
    tool, events = monitoring.OPTIMIZER_ID, monitoring.events

    def note_start(_code: Any, _offset: int) -> None:
        """Count a start, and write at the wanted one."""
        starts[0] += 1
        if starts[0] == point:
            put(Config(2.0))

    with walk_in_parts(), CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        for _ in range(2):
            model(source)
            ctx.flush()
        monitoring.use_tool_id(tool, "writes in some tries")
        try:
            monitoring.register_callback(tool, events.PY_START, note_start)
            for call in range(MOST_CALLS):
                monitoring.set_events(tool, events.PY_START)
                model(source)
                monitoring.set_events(tool, 0)
                if call == after:
                    put(Config(2.0))
                if ctx.prepare_outcomes[ReplayOutcome.DONE] > 0:
                    break
        finally:
            monitoring.free_tool_id(tool)
        for _ in range(WARM_CALLS):
            model(source)
            ctx.flush()
        replays = ctx.replay_outcomes[ReplayOutcome.DONE]
        get().scale = 7.0
        result = model(source)
        with ctx.unrecorded():
            is_right = torch.equal(result, torch.relu(model.lin(source)) * 7.0)
    return Followed(starts[0], call + 1, replays, is_right, ctx.replay_refusal)


def judge_writes(kinds: tuple[str, ...] = HELD_KINDS) -> list[str]:
    """Write at many points of the tries of a model and after each of them (follow_with_write).  A write inside of the
    forward refuses its input for some calls, and one between two calls refuses nothing."""
    problems = []
    for kind in kinds:
        # The first try of a process fills tables, so the second one tells the counts.
        follow_with_write(kind)
        alone = follow_with_write(kind)
        if alone.tries < 4 or not alone.replays or not alone.is_right:
            problems.append(f"{kind}: with no write: {alone}")
        points = sorted({*range(1, alone.starts, max(1, alone.starts // POINTS)), alone.starts - 1})
        inside = {point: follow_with_write(kind, point=point) for point in points}
        between = {after: follow_with_write(kind, after=after) for after in range(alone.tries)}
        for name, found in (("at the start", inside), ("after the try", between)):
            problems += [f"{kind}: a write {name} {place}: {followed}" for place, followed in found.items()
                         if not followed.replays or not followed.is_right or (followed.refusal and found is between)]
    return problems


class Keeper(nn.Module):
    """A layer that reads one value and gives it back."""

    def __init__(self, value: Any) -> None:
        """Keep the value."""
        super().__init__()
        self.value = value

    def forward(self, _source: torch.Tensor) -> Any:
        """The value."""
        return self.value


def make_function() -> Callable[..., Any]:
    """A new function with a default of each kind and an annotation."""

    def compute(first: int = 1, *, second: int = 2) -> int:
        """The sum."""
        return first + second

    return compute


# A maker of a value for each class of C and each form of an object that the walk follows and that has a field, and a class that
# its objects can get, or None.
VALUES: dict[str, tuple[Callable[[], Any], Callable[[], type] | None]] = {
    "a function": (make_function, None),
    "a method": (lambda: types.MethodType(make_function(), 1), None),
    "a function of C": (lambda: [1].append, None),
    "a partial": (lambda: functools.partial(make_function(), 1), None),
    "a memo": (lambda: functools.lru_cache(make_function()), None),
    "a property": (lambda: property(make_function()), None),
    "a static method": (lambda: staticmethod(make_function()), None),
    "a class method": (lambda: classmethod(make_function()), None),
    "a cached property": (lambda: functools.cached_property(make_function()), None),
    "a module": (lambda: types.ModuleType("module_of_the_walk"), lambda: type("Module", (types.ModuleType,), {})),
    "a defaultdict": (lambda: collections.defaultdict(make_function()), None),
    "an OrderedDict": (lambda: collections.OrderedDict(one=1, two=2), None),
    "a namespace": (lambda: types.SimpleNamespace(one=1), None),
    "a logger": (lambda: logging.Logger("walk"), lambda: type("Logger", (logging.Logger,), {})),
    "an object": (lambda: Config(1.0), lambda: type("Config", (), {})),
    "an object with a slot": (SlotHolder, lambda: type("SlotHolder", (), {"__slots__": ("config",)})),
    "an object with no field": (lambda: type("Thing", (), {"__slots__": ()})(), lambda: type("Thing", (), {"__slots__": ()})),
    "a number": (lambda: type("Number", (int,), {})(1), lambda: type("Number", (int,), {})),
    "a class": (lambda: Meta("Kind", (), {}), lambda: type("Meta", (type,), {}))}
# The writes of a field by a method.
WRITES_BY_METHOD: dict[str, Callable[[Any], Any]] = {
    "a partial": lambda value: value.__setstate__((make_function(), (2,), {}, None)),
    "a property": lambda value: value.__init__(make_function()),
    "a static method": lambda value: value.__init__(make_function()),
    "a class method": lambda value: value.__init__(make_function()),
    "a namespace": lambda value: value.__init__(one=2)}
# The fields that the walk does not read: the texts of a value, what only the interpreter or a type checker asks for, and the
# function that makes the annotations.  The walk reads the annotations themselves, and the first question for them runs that
# function as code of the forward.
UNREAD = frozenset({"__doc__", "__name__", "__qualname__", "__type_params__", "__isabstractmethod__", "__abstractmethods__",
                    "__annotate__"})


def judge_fields() -> list[str]:
    """Write each field of each value of VALUES that a program can write, and ask a kept walk of the value for its state.

    CPython lists the fields, so a field of a later version of it counts here too.
    """
    problems, count, told = [], 0, Told(names=frozenset({"__annotations__"}))
    with CrucibleNative() as ctx:
        module, handle = ctx._dispatch.replay_module(), ctx._handle

        def is_found(value: Any, write: Callable[[], Any]) -> bool | None:
            """Whether a kept walk of the value ends with a write, or None for a write that raises an error."""
            pins = ReplayPins(Keeper(value), frozenset(), told)
            plan = module.keep(handle, pins.walked_state())
            if not module.holds(plan):
                problems.append(f"the walk of {value!r} does not hold before a write")
            try:
                write()
            except (AttributeError, TypeError, ValueError):
                return None
            return not module.holds(plan)

        for name, (make, other) in VALUES.items():
            fields = {key: field for base in reversed(type(make()).__mro__) for key, field in vars(base).items()
                      if isinstance(field, (types.GetSetDescriptorType, types.MemberDescriptorType))}
            for key, field in fields.items():
                for new in (None, {"one": 2}, (2,), 2, "text", make_function(), make_function().__code__,
                            None if other is None else other()):
                    value = make()
                    before = getattr(value, key, None)
                    found = is_found(value, lambda value=value, field=field, new=new: field.__set__(value, new))
                    if found is None or getattr(value, key, None) is before:
                        continue
                    count += 1
                    if not found and key not in UNREAD and (name, key) != ("a function", "__module__"):
                        problems.append(f"a kept walk holds after a write of the field {key} of {name}")
            if name in WRITES_BY_METHOD:
                value = make()
                if not is_found(value, functools.partial(WRITES_BY_METHOD[name], value)):
                    problems.append(f"a kept walk holds after a method wrote {name}")
    return problems + ([] if count > 40 else [f"the case finds {count} writes"])


def judge_unheld() -> list[str]:
    """Take the row of a class of C out of the table of the fields, as a new kind of read has none, and call a model that
    reads such a field."""
    (model, _, put), source, problems = make_held("partial"), torch.randn(4, WIDTH), []
    put(Config(2.0))
    if ReplayPins(model, frozenset()).walked_state() is None:
        problems.append("a walk of a partial has no state")
    with mock.patch.dict(replay_pins._WRITTEN_FIELDS, {id(functools.partial): ()}):
        if ReplayPins(model, frozenset()).walked_state() is not None:
            problems.append("a walk that read a field with no answer has a state")
        with walk_in_parts(), CrucibleNative() as ctx, torch.no_grad():
            ctx.enable_region_replay(model)
            kept, watches = ctx._live_forwards()[0].kept_walk, []
            for _ in range(WARM_CALLS):
                model(source)
                ctx.flush()
                watches.append(kept._watch is not None)
            if not ctx.replay_outcomes[ReplayOutcome.DONE] or kept._lost == 0:
                problems.append(f"{ctx.replay_outcomes[ReplayOutcome.DONE]} calls replay, the session lost {kept._lost} walks, and "
                                f"it kept one after the calls {watches}")
    return problems


def judge_lost() -> list[str]:
    """Write the state of a model after each of its first calls, and count the tries that lose their walk."""
    (model, _, put), source = make_held("attribute"), torch.randn(4, WIDTH)
    lost, take = [], KeptWalk.take

    def note_loss(kept: KeptWalk, *args: Any) -> Any:
        """Keep whether a try found a walk that a write ended."""
        had = kept._watch is not None
        pins = take(kept, *args)
        lost.append(had and pins is None)
        return pins

    problems = []
    with walk_in_parts(), mock.patch.object(KeptWalk, "take", note_loss), CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        for _ in range(12):
            model(source)
            ctx.flush()
            put(Config(2.0))
        if not any(lost) or ctx.replay_outcomes[ReplayOutcome.DONE] != 0:
            problems.append(f"{sum(lost)} of {len(lost)} tries lose their walk, and "
                            f"{ctx.replay_outcomes[ReplayOutcome.DONE]} calls replay between the writes")
        for _ in range(WARM_CALLS):
            model(source)
            ctx.flush()
        if ctx.replay_outcomes[ReplayOutcome.DONE] == 0:
            problems.append(f"no call replays after the last write: {dict(ctx.replay_refusals)}, {ctx.replay_refusal}")
    return problems


def judge_later() -> list[str]:
    """Write the state of a model after each few calls, or give it inputs of two sizes in rows, and count the calls that each
    plan after the first one takes."""
    problems = []
    for way in ("a write", "another size"):
        (model, _, put), sources, rows = make_held("attribute"), [torch.randn(rows, WIDTH) for rows in (3, 4)], []
        with walk_in_parts(), CrucibleNative() as ctx, torch.no_grad():
            ctx.enable_region_replay(model)
            for period in range(12):
                source = sources[period % 2 if way == "another size" else 0]
                plans, before = ctx.prepare_outcomes[ReplayOutcome.DONE], ctx.replay_outcomes[ReplayOutcome.DONE]
                calls = 0
                while ctx.prepare_outcomes[ReplayOutcome.DONE] == plans and calls < MOST_CALLS:
                    model(source)
                    ctx.flush()
                    calls += 1
                # A new plan compares its first two calls with the forward, so four of these calls replay.
                for _ in range(6):
                    model(source)
                    ctx.flush()
                rows.append((calls, ctx.replay_outcomes[ReplayOutcome.DONE] - before))
                if way == "a write":
                    put(Config(2.0))
        # A region of another size takes two calls more for its first plan.
        late = [row for row in rows[1:] if row[0] > (1 if way == "a write" else 4) or row[1] != 4]
        if rows[0][0] < 5 or late or (way == "another size" and any(calls > 2 for calls, _ in rows[2:])):
            problems.append(f"{way}: the periods take {rows}, each with the calls up to the plan and the replays after it")
    return problems


def judge_imports() -> list[str]:
    """Import another module after each try of a model, or the one that its forward reads, and count the lost walks."""
    problems, read_name = [], "rate_of_the_walk"

    def load(name: str) -> None:
        """Put a new module with a number into the loaded ones."""
        sys.modules[name] = types.ModuleType(name)
        sys.modules[name].config = Config(2.0)

    def read(_model: nn.Module) -> float:
        """The number of the module."""
        import rate_of_the_walk
        return rate_of_the_walk.config.scale

    for name, loses in (("another_module_of_the_walk", False), (read_name, True)):
        (model, *_), source = make_held("attribute"), torch.randn(4, WIDTH)
        model.read = read
        load(read_name)
        with walk_in_parts(), CrucibleNative() as ctx, torch.no_grad():
            ctx.enable_region_replay(model)
            for _ in range(MOST_CALLS):
                model(source)
                ctx.flush()
                if ctx.prepare_outcomes[ReplayOutcome.DONE] > 0:
                    break
                load(name)
            is_lost, plans = ctx._live_forwards()[0].kept_walk._lost > 0, ctx.prepare_outcomes[ReplayOutcome.DONE]
        del sys.modules[name]
        sys.modules.pop(read_name, None)
        if is_lost is not loses or plans != 1:
            problems.append(f"an import of {name} after each try loses the walk: {is_lost}, and the model gets {plans} plans")
    return problems


def wrap(inner: Callable[[Config], float]) -> Callable[[Config], float]:
    """A function that calls another one."""
    return lambda config: inner(config)


class Timed(nn.Module):
    """A layer that reads a number through some functions, and that asks for the time while told so."""

    def __init__(self) -> None:
        """Make the layer and the functions."""
        super().__init__()
        self.lin, self.is_timed, self.config = nn.Linear(WIDTH, WIDTH), True, Config(2.0)
        self.read: Callable[[Config], float] = lambda config: config.scale
        for _ in range(12):
            self.read = wrap(self.read)

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """The layer, times the number."""
        if self.is_timed and time.perf_counter_ns() == 0:
            return source
        return torch.relu(self.lin(source)) * self.read(self.config)


def judge_refused() -> list[str]:
    """Take away the cause of a refusal, and count the calls up to the plan of a walk with more parts than a try of a
    refused input has calls."""
    problems, model, source, parts = [], Timed().eval(), torch.randn(4, WIDTH), []
    put = KeptWalk.put

    def note_part(kept: KeptWalk, *args: Any, is_split: bool = False) -> None:
        """Keep that a call walked a part alone."""
        parts.append(is_split)
        put(kept, *args, is_split=is_split)

    with walk_in_parts(2), mock.patch.object(KeptWalk, "put", note_part), CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        for _ in range(MOST_CALLS):
            model(source)
            ctx.flush()
            if ctx.replay_refusal is not None:
                break
        model.is_timed = False
        parts.clear()
        for calls in range(MOST_CALLS):
            if ctx.prepare_outcomes[ReplayOutcome.DONE] > 0:
                break
            model(source)
            ctx.flush()
        if sum(parts) <= crucible_native.TRY_CALLS or calls > sum(parts) + 8:
            problems.append(f"the plan comes {calls} calls after the cause of the refusal went away, with a walk in "
                            f"{sum(parts)} parts: {ctx.replay_refusal}")
    return problems


def make_program(helpers: int, kinds: frozenset[str]) -> nn.Module:
    """A model whose code names some helper functions, and whose forward learns some kinds of facts: the code of a library that
    reads a state (readers), one that reads a state of torch._VF, which only the walk of the code that ran reaches (late), and
    a whole namespace that code of a library reads (namespace)."""
    space: dict[str, Any] = {"nn": nn, "torch": torch, "tree_map": _pytree.tree_map, "copy": copy, "Config": Config}
    names = [f"helper_{place}" for place in range(helpers)]
    lines = [f"def {name}(x): return x" for name in names]
    lines.append(f"def select(x): return x if x is not None else [{', '.join(names)}]")
    result = "select(self.lin(x)) * " + ("copy.copy(self.config).scale" if "namespace" in kinds else "self.config.scale")
    result = f"torch.split({result}, {WIDTH}, -1)[0]" if "late" in kinds else result
    lines += ["class Program(nn.Module):", "    def __init__(self):", "        super().__init__()",
              f"        self.lin, self.config = nn.Linear({WIDTH}, {WIDTH}), Config(2.0)", "    def forward(self, x):",
              f"        return tree_map(lambda value: value, [{result}])[0]" if "readers" in kinds else f"        return {result}"]
    exec(compile("\n".join(lines), "/program/helpers.py", "exec"), space)
    return space["Program"]().eval()


def judge_calls() -> list[str]:
    """Count the calls up to the first plan.  Two calls give the region.  A session that walks again in each try spends one try
    on the code of a large model, one on each kind of facts, and the last one gives the plan.  A walk in parts gets no other
    call than these.  Two readers of a state cost one try together."""
    problems, source = [], torch.randn(4, WIDTH)
    for kinds in (frozenset(), {"readers"}, {"late"}, {"readers", "late"}, {"namespace"}, {"readers", "namespace"},
                  {"readers", "late", "namespace"}):
        for helpers in (4, 120, 1_100):
            most = 3 + bool(kinds & {"readers", "late"}) + ("namespace" in kinds) + (helpers > replay_pins._MOST_FUNCTIONS)
            model = make_program(helpers, frozenset(kinds))
            with CrucibleNative() as ctx, torch.no_grad():
                ctx.enable_region_replay(model)
                for calls in range(1, 20):
                    model(source)
                    ctx.flush()
                    if ctx.prepare_outcomes[ReplayOutcome.DONE] > 0:
                        break
            if calls > most:
                problems.append(f"a model with {helpers} helpers and the facts {sorted(kinds)} gets its plan after {calls} calls, and "
                                f"{most} are enough: {dict(ctx.replay_refusals)}")
    return problems


def make_reader_of_nothing() -> Callable[[Any], Any]:
    """A function whose closure cell is empty, so nothing tells its first content."""

    def read(value: Any) -> Any:
        """Read the cell."""
        return value * late

    return read
    late = 1.0


class OwnNamespace:
    """An object whose class gives another __dict__ than CPython."""

    @property
    def __dict__(self) -> dict[str, Any]:
        """A new dict for each question."""
        return {"scale": 3.0}


def judge_door() -> list[str]:
    """Take each kind of object two times, and let the walk of a large model start again.

    Each answer of the door is the first one.  A walk of all code that gets too large leaves nothing of what it read, so the
    walk after it finds what a walk of the code that ran finds alone.  The door hears each dict that the plan watches.
    """
    problems, door, config, weight = [], replay_pins._Door(None), Config(2.0), torch.ones(2)
    rows = {"an object": (config, vars(config)), "an object with a __dict__ of its class": (OwnNamespace(), None),
            "a class": (Config, None), "a number": (2.0, None), "a tensor": (weight, vars(weight)),
            "a module of Python": (nn.functional, vars(nn.functional))}
    for name, (value, namespace) in rows.items():
        first, second = door.take(value, name), door.take(value, name)
        if first[0] is not type(value) or first[2] is not namespace or any(one is not two for one, two in zip(first, second)):
            problems.append(f"the door gives {first} for {name}, and then {second}")
    model = make_program(replay_pins._MOST_FUNCTIONS + 100, frozenset())
    # The walk meets one of the first and of the last helpers before it gets too large.
    space = type(model).forward.__globals__
    helpers = sorted(name for name in space if name.startswith("helper_"))
    space[helpers[0]] = space[helpers[-1]] = make_reader_of_nothing()
    again, alone = ReplayPins(model, frozenset()), ReplayPins(model, frozenset(), Told(codes=frozenset()))
    found, wanted = ({**facts_of(pins._walk), "heard": set(pins._walk.door.dicts), "classes": set(pins._walk.door.classes)}
                     for pins in (again, alone))
    if again.ran != frozenset():
        problems.append("the walk of all code of a large model comes to its end")
    problems += [f"a walk that starts again differs in {name}" for name in wanted if found[name] != wanted[name]]
    unheard = [again.owner_name(owner) for owner in again.dicts if id(owner) not in again._walk.door.dicts]
    return problems + ([f"the plan watches {unheard}, and no log hears them"] if unheard else [])


def judge_owner_names() -> list[str]:
    """Ask the pins for the name of the __dict__ of a layer, of a function of the program and of no pinned object."""
    model = make_program(1, frozenset())
    pins, select = ReplayPins(model, frozenset()), type(model).forward.__globals__["select"]
    rows = ((vars(model.lin), "lin.__dict__"), (vars(select), "the function select.__dict__"), ({}, "a pinned dict"))
    return [f"the name of {expected} is {name}" for owner, expected in rows if (name := pins.owner_name(owner)) != expected]


def judge_count() -> list[str]:
    """Compare the early count of the functions with a whole walk, for a part of the programs of test_late_writes.py and for
    chains of helpers."""
    problems, counts = [], []
    models = {name: test_late_writes.make_space(test_late_writes.CASES[name])["model"]
              for name in list(test_late_writes.CASES)[::PROGRAMS_OF_ONE]}
    models |= {f"{helpers} helpers": make_program(helpers, frozenset({"readers"})) for helpers in (300, 900)}
    for name, model in models.items():
        reached = len(ReplayPins(model, frozenset())._walk.functions)
        classes = [type(module) for module in model.modules()]
        counted = next(bound for bound in range(reached + 2) if not replay_pins._has_more_functions(classes, bound))
        counts.append((counted, reached))
        if counted > reached or (name.endswith("helpers") and counted < int(name.split()[0])):
            problems.append(f"{name}: the count finds {counted} functions, and the walk reaches {reached}")
    return problems + ([] if any(counted > 0 for counted, _ in counts) else ["the count finds no function"])


class Machine(nn.Module):
    """A forward that moves an object with slots from one class to another one, as a state machine does."""

    def __init__(self) -> None:
        """Make the object."""
        super().__init__()
        self.lin, self.holder = nn.Linear(WIDTH, WIDTH), SlotHolder()
        self.holder.config, self.other = Config(2.0), type("SlotHolder", (), {"__slots__": ("config",)})

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """The layer, times the number of the object in its next class."""
        self.holder.__class__ = self.other if type(self.holder) is SlotHolder else SlotHolder
        return torch.relu(self.lin(source)) * self.holder.config.scale


def judge_layers() -> list[str]:
    """Write the tree of a model in the middle of its tries, as another thread does, and let a forward write the class of an
    object.  Neither is a defect of the session."""
    problems, source = [], torch.randn(4, WIDTH)
    monitoring, tool = sys.monitoring, sys.monitoring.OPTIMIZER_ID
    # The function starts of the walk of the tree are the first ones of a try.
    for point in range(1, 120, 3):
        (model, *_), starts = make_held("attribute", extra=2), [0]

        def note_start(_code: Any, _offset: int, model: nn.Module = model, starts: list[int] = starts, point: int = point) -> None:
            """Count a start, and put another layer into the tree and a new one beside it at the wanted one."""
            starts[0] += 1
            if starts[0] == point:
                model.extra[1] = nn.Linear(2, 2)
                model.extra.append(nn.Linear(2, 2))

        with CrucibleNative() as ctx, torch.no_grad():
            ctx.enable_region_replay(model)
            for _ in range(2):
                model(source)
                ctx.flush()
            monitoring.use_tool_id(tool, "layers of the tries")
            try:
                monitoring.register_callback(tool, monitoring.events.PY_START, note_start)
                monitoring.set_events(tool, monitoring.events.PY_START)
                model(source)
                monitoring.set_events(tool, 0)
            finally:
                monitoring.free_tool_id(tool)
            for _ in range(WARM_CALLS):
                result = model(source)
                ctx.flush()
            with ctx.unrecorded():
                is_right = torch.equal(result, Held.forward(model, source))
            if "own error" in ctx.replay_refusals or not is_right or not ctx.replay_outcomes[ReplayOutcome.DONE]:
                problems.append(f"a write of the layers at the start {point}: {dict(ctx.replay_refusals)}, "
                                f"{ctx.replay_outcomes[ReplayOutcome.DONE]} calls replay, and the last one is right: {is_right}")
    with walk_in_parts(), CrucibleNative() as ctx, torch.no_grad():
        model = Machine().eval()
        ctx.enable_region_replay(model)
        for _ in range(WARM_CALLS):
            model(source)
            ctx.flush()
        if "own error" in ctx.replay_refusals or "writes the class of" not in str(ctx.replay_refusal):
            problems.append(f"a forward that writes the class of an object: {dict(ctx.replay_refusals)}, {ctx.replay_refusal}")
    return problems


def judge_steps() -> list[str]:
    """Count the steps of the walk in each call of a model, and look which calls run a trace."""
    problems, rows, take_steps, enter = [], [], ReplayPins._take_steps, crucible_native.ForwardTrace.__enter__

    def note_steps(pins: ReplayPins, told: Told, most: int | None) -> None:
        """Keep the bound and the steps of a call."""
        take_steps(pins, told, most)
        rows.append([most, pins.steps, False])

    def note_trace(trace: Any) -> Any:
        """Keep that the call of the last walk runs a trace."""
        rows[-1][2] = True
        return enter(trace)

    (model, *_), source, bound = make_held("dict"), torch.randn(4, WIDTH), 8
    with walk_in_parts(bound), mock.patch.object(ReplayPins, "_take_steps", note_steps), mock.patch.object(
            crucible_native.ForwardTrace, "__enter__", note_trace), CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        for _ in range(WARM_CALLS):
            model(source)
            ctx.flush()
        if ctx.replay_outcomes[ReplayOutcome.DONE] == 0:
            problems.append(f"no call replays: {dict(ctx.replay_refusals)}, {ctx.replay_refusal}")
    if rows[0][:2] != [None, 0]:
        problems.append(f"the first try, which finds the code of the forward alone, walks {rows[0]}")
    # The last function of a call, with the values that it reads, can take some steps past the bound.
    over = [row for row in rows[1:] if row[0] != bound or row[1] > bound + 24 or (row[2] and row[1] > bound)]
    if over or not any(steps >= bound and not has_trace for _, steps, has_trace in rows):
        problems.append(f"the calls walk {rows}, each with the bound, the steps and whether it runs a trace")
    return problems


def judge_ends() -> list[str]:
    """End a model, its wrap and its session while a walk of it waits for the next try."""
    problems = []
    for way in ("model", "wrap", "session"):
        (model, get, _), source = make_held("attribute"), torch.randn(4, WIDTH)
        with walk_in_parts(), torch.no_grad(), contextlib.ExitStack() as stack:
            ctx = stack.enter_context(CrucibleNative())
            ctx.enable_region_replay(model)
            for _ in range(MOST_CALLS):
                model(source)
                ctx.flush()
                if ctx.replay_counts()["plans"] > 0:
                    break
            module, entry = ctx._dispatch.replay_module(), ctx._live_forwards()[0]
            had = entry.kept_walk._watch is not None and ctx.prepare_outcomes[ReplayOutcome.DONE] == 0
            is_alive, namespace = weakref.ref(model), get().__dict__
            # The entry holds the walk, and the walk holds the model.
            del entry
            if way == "wrap":
                ctx.disable_region_replay(model)
            elif way == "session":
                stack.close()
            else:
                del model, get, _
                gc.collect()
            plans, log = module.counts()["plans"], []
            module.begin_log(log)
            namespace["late"] = 1.0
            module.end_log(log)
        if not had or plans or log or (way == "model" and is_alive() is not None):
            problems.append(f"the end of the {way}: a walk waited: {had}, {plans} plans stay, the log hears {log}, and the "
                            f"model lives: {is_alive() is not None}")
    return problems


def judge_places() -> list[str]:
    """Take each place of a plan, and let a model go on with no kept walk."""
    problems, (model, *_), source = [], make_held("attribute"), torch.randn(4, WIDTH)
    with walk_in_parts(), CrucibleNative() as ctx, torch.no_grad():
        module, plans = ctx._dispatch.replay_module(), []
        empty = ((),) * 8
        while (plan := module.keep(ctx._handle, empty)) is not None:
            plans.append(plan)
        ctx.enable_region_replay(model)
        for call in range(WARM_CALLS):
            if call == 5:
                # Two tries keep no walk, and the next one with the whole walk finds no place for its plan.  After a second
                # one, the model runs eagerly for the rest of the session.
                plans.clear()
            model(source)
            ctx.flush()
        if ctx.replay_outcomes[ReplayOutcome.DONE] == 0:
            problems.append(f"no call replays after the places are free: {dict(ctx.replay_refusals)}, {ctx.replay_refusal}")
    return problems


def judge_waiting() -> list[str]:
    """Open a plan in the end of another one, which waited for the thread of its session.

    The plan holds the last reference of a weight.  So its end ends the weight, and the finalizer of the weight runs code
    of the program.  The place of the ended plan is free for that code, and the plan that it opens there must stay.
    """
    problems, opened, source = [], [], torch.randn(4, WIDTH)
    model = nn.Sequential(nn.Linear(WIDTH, WIDTH), nn.ReLU())
    with CrucibleNative() as ctx, torch.no_grad():
        module, handle, empty = ctx._dispatch.replay_module(), ctx._handle, ((),) * 8
        ctx.enable_region_replay(model)
        for _ in range(MOST_CALLS):
            model(source)
            ctx.flush()
            if ctx.replay_outcomes[ReplayOutcome.DONE] > 0:
                break
        weakref.finalize(model[0].weight, lambda: opened.append(module.keep(handle, empty)))
        planned = ctx._live_forwards()[0].planned

        def end_plan() -> None:
            """End the plan and each other owner of the weight, on a thread that does not hold the Vigil."""
            planned[0] = None
            del model[0].weight
            gc.collect()

        thread = threading.Thread(target=end_plan)
        thread.start()
        thread.join()
        waits = module.counts()["plans"] == 1 and not opened
        outer = module.keep(handle, empty)
        held, plans = [module.holds(plan) for plan in (*opened, outer)], module.counts()["plans"]
        # The ended plan left its place, so the two open plans are the only ones.
        if not waits or held != [True, True] or plans != 2:
            problems.append(f"the plan waited: {waits}, the plans of its end and of the call after it stay: {held}, and "
                            f"{plans} places have a plan")
        opened.clear()
    return problems


def judge_module() -> list[str]:
    """Ask keep and holds of the replay module for a small state."""
    problems, table, names, content = [], {"one": 1}, {"one": 1, "two": 2}, [1]

    class Kind:
        """A class of the program."""

    def compute() -> list[int]:
        """The content of the cell."""
        return content

    cell, thing = compute.__closure__[0], Kind()

    def state_of(**others: Any) -> tuple[Any, ...]:
        """A state with the objects above."""
        parts = {"dicts": (table,), "globals": ((names, frozenset({"one"})),), "types": (Kind,), "functions": (compute,),
                 "references": (0, cell, cell.cell_contents), "objects": (thing, type(thing), thing.__dict__), "probes": (),
                 "lists": ((content, tuple(content)),)}
        return tuple((parts | others).values())

    def write_cell() -> None:
        """Give the cell another list."""
        nonlocal content
        content = [1]

    changes: dict[str, tuple[Callable[[], Any], bool]] = {
        "a write of a dict": (lambda: table.update(one=2), False),
        "a write of a name": (lambda: names.update(one=2), False),
        "a write of another name": (lambda: names.update(two=3), True),
        "a write of a class": (lambda: setattr(Kind, "size", 1), False),
        "another code of a function": (lambda: setattr(compute, "__defaults__", None), False),
        "another content of a cell": (write_cell, False),
        "another class of an object": (lambda: setattr(thing, "__class__", type("Other", (), {})), False),
        "an item of a list": (lambda: content.append(2), False),
        "nothing": (lambda: None, True)}
    with CrucibleNative() as ctx:
        module, handle = ctx._dispatch.replay_module(), ctx._handle
        for name, (change, is_same) in changes.items():
            plan = module.keep(handle, state_of())
            before = module.holds(plan)
            change()
            if not before or module.holds(plan) is not is_same:
                problems.append(f"{name}: the state holds before it: {before}, and after it: {module.holds(plan)}")
            module.drop(plan)
            if module.holds(plan):
                problems.append(f"{name}: the state holds after the end of the plan")
        if module.keep(handle, state_of(references=(0, cell, None))) is not None:
            problems.append("a state that changed before gets a plan")
        slotted, slot = SlotHolder(), vars(SlotHolder)["config"]
        held = state_of(references=(slot, slotted, slot))
        plan, slotted.__class__ = module.keep(handle, held), type("SlotHolder", (), {"__slots__": ("config",)})
        if plan is None or module.keep(handle, held) is not None:
            problems.append(f"an object with slots gets a plan: {plan is not None}, or also after it got a class with other slots")
        # A field of C that is null reads as None, and nobody asked the function for its annotations.
        empty = state_of(references=(vars(property)["fset"], property(compute), None, 4, compute, 4))
        plan = module.keep(handle, empty)
        before, _ = module.holds(plan), compute.__annotations__
        if not before or module.holds(plan):
            problems.append(f"a state with empty fields holds: {before}, and also after the first question for annotations")
        module.drop(plan)
        silent = types.new_class("Silent", (), {"metaclass": type("Meta", (type,), {"mro": lambda cls: type.mro(cls)})})
        if module.keep(handle, state_of(types=(silent,))) is not None:
            problems.append("a class whose changes give no event gets a plan")
        for wrong in ((), (handle,), (handle, ()), ("one", state_of()), (handle, state_of(dicts=(1,)))):
            with contextlib.suppress(TypeError):
                module.keep(*wrong)
                problems.append(f"keep takes {len(wrong)} wrong arguments")
        with contextlib.suppress(TypeError):
            module.holds(None)
            problems.append("holds takes no plan")
        gc.collect()
        if (plans := module.counts()["plans"]) != 0:
            problems.append(f"{plans} plans stay")
    return problems


CASES: dict[str, Callable[[], list[str]]] = {
    "same": judge_same,
    "writes": judge_writes,
    "silent": functools.partial(judge_writes, SILENT_KINDS),
    "fields": judge_fields,
    "unheld": judge_unheld,
    "lost": judge_lost,
    "later": judge_later,
    "imports": judge_imports,
    "refused": judge_refused,
    "calls": judge_calls,
    "count": judge_count,
    "door": judge_door,
    "owners": judge_owner_names,
    "layers": judge_layers,
    "steps": judge_steps,
    "ends": judge_ends,
    "places": judge_places,
    "waiting": judge_waiting,
    "module": judge_module,
}


def main(names: list[str]) -> int:
    """Run the named cases, or each one (run_cases)."""
    torch.set_num_threads(1)
    return run_cases("test_kept_walk", CASES, names)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

#!/usr/bin/env python3
"""A call replays with its tensors by name and with constants, and a plan answers only calls with the same ones.

Each case calls a forward with another source each time, and it compares each result
with the one of the forward itself.  The forward branches on its constants, so a plan
that answers a call with another constant gives a wrong result.

    replayed    calls by name, by position and name, with constants, with **kwargs and
                with a default replay
    turns       calls of some forms in turn: other constants, equal ones of other
                classes, an absent name beside None, and another order of the names.
                Each result is right, and each form keeps its plan beside the others
    eager       a list, a dict or an object as an argument, a tensor of a subclass and a
                counter as an argument run eagerly, and the log names the reason
    changed     the state behind a constant changes, such as the one of a member of an
                enum, or another constant that looks equal comes
    misses      calls with another constant each time begin no replay, and the session
                stops to search for their form
    objects     the calls of a decode with a cache pause, also when each first call of a round
                has None in its place and replays
    mixed       a tuple, a size and a member of an enum replay in turns with a list or a dict in
                the same place, and None replays after a counter
    skipped     a running pause takes each call with its names and an object, and none with other
                names, with None, with grad mode or on another thread
    paused      calls of a form that never replay, such as ones with another shape each
                time, run with no search and no record, and they replay after the reason
                ends
    tries       a program that gives another shape in each call pays for no try of a plan,
                and each other program gets its first replay at a fixed call
    places      the plain calls of a model get a number before the forms of another one
    replaced    a later form takes the place of an unused one, a bounded number of times
    returned    an argument that the forward gives back is the same object
    outside     a call with grad mode, one on another thread and one with a name that the
                forward does not have run as they do with no session
    ended       the replays of the forms end with the wrap, with the model and with the
                session
    library     a decoder with the usual names of a library replays

Usage:
    python test_call_forms.py [CASE ... | --part K/N]

Exit 0 when each case passes, 1 otherwise.
"""

from __future__ import annotations

import collections
import contextlib
import enum
import functools
import gc
import itertools
import math
import sys
import threading
import time
import weakref
from collections.abc import Callable, Iterator, Sequence
from pathlib import Path
from typing import Any, NamedTuple
from unittest import mock

import torch
from torch import nn

sys.path.insert(0, str(Path(__file__).resolve().parent))

import call_form
import crucible_native
from call_form import MISSES_BETWEEN_PAUSES, MISSES_TO_PAUSE, MOST_FORMS
from case_runner import run_cases, wait_for_other_region, wait_for_regions
from crucible_native import CrucibleNative, ReplayOutcome

SIZE = 4
CALLS = 40
# The calls of a new replay that run the forward: two for the region, one for the plan, and two follows.
EAGER_CALLS = 5


class Net(nn.Module):
    """A layer whose forward branches on each argument."""

    def __init__(self) -> None:
        """Make the layer."""
        super().__init__()
        self.lin = nn.Linear(SIZE, SIZE)

    def forward(self, source: torch.Tensor, other: torch.Tensor | None = None, scale: Any = 1.0, flag: Any = None,
                **options: Any) -> torch.Tensor:
        """The layer, with an op or a number for each argument."""
        result = self.lin(source)
        if other is not None:
            result = result * other
        if isinstance(scale, (int, float)):
            result = result * scale + len(type(scale).__name__)
        if flag is not None:
            result = result + len(repr(flag))
        for place, name in enumerate(options):
            result = result + options[name] * (place + 1.0)
        return result


# A call of a model with a source: its positional arguments and its keywords.
Style = Callable[[torch.Tensor], tuple[tuple[Any, ...], dict[str, Any]]]

# Each way of a call that must replay.
REPLAYED: dict[str, Style] = {
    "by position": lambda source: ((source,), {}),
    "by name": lambda source: ((), {"source": source}),
    "by position and by name": lambda source: ((source,), {"other": source + 1.0}),
    "two names": lambda source: ((), {"other": source + 1.0, "source": source}),
    "None by position": lambda source: ((source, None), {}),
    "None by name": lambda source: ((source,), {"other": None}),
    "constants by position": lambda source: ((source, None, 2.0, True), {}),
    "constants by name": lambda source: ((source,), {"scale": 3, "flag": "text"}),
    "constants of torch": lambda source: ((source,), {"flag": (torch.float32, torch.device("cpu"), torch.Size([2]))}),
    "NaN": lambda source: ((source,), {"flag": float("nan")}),
    "other names": lambda source: ((source,), {"first": source * 2.0, "second": source * 3.0}),
}

# The calls that take turns, five of each style in a row.
TURNS: dict[str, tuple[Style, ...]] = {
    "another number": tuple(functools.partial(lambda number, source: ((source,), {"scale": number}), number)
                            for number in (2.0, 3.0)),
    "equal numbers of other classes": tuple(
        functools.partial(lambda number, source: ((source,), {"scale": number}), number) for number in (1, True, 1.0)),
    "the two zeros": tuple(functools.partial(lambda number, source: ((source,), {"flag": number}), number)
                           for number in (0.0, -0.0)),
    "a constant beside none": (lambda source: ((source,), {}), lambda source: ((source,), {"flag": "text"})),
    "a name with None beside none": (lambda source: ((source,), {}), lambda source: ((source,), {"flag": None})),
    "position beside name": (lambda source: ((source, source + 1.0), {}),
                             lambda source: ((source,), {"other": source + 1.0})),
    "another order of the names": (
        lambda source: ((source,), {"first": source * 2.0, "second": source * 3.0}),
        lambda source: ((source,), {"second": source * 3.0, "first": source * 2.0})),
    "a tensor in the place of a constant": (
        lambda source: ((source, None), {}), lambda source: ((source, source + 1.0), {})),
}


class Options:
    """An object of the program."""

    def __repr__(self) -> str:
        """A text with no address."""
        return "Options()"


class Marked(torch.Tensor):
    """A subclass of torch.Tensor."""


# Each way of a call that must run eagerly, and the reason in the counts of the session.
EAGER: dict[str, tuple[str, Style]] = {
    "list": ("argument", lambda source: ((source,), {"flag": [1, 2]})),
    "dict": ("argument", lambda source: ((source, None, 1.0, {"a": 1}), {})),
    "object": ("argument", lambda source: ((source,), {"flag": Options()})),
    "tensor of a subclass": ("argument", lambda source: ((), {"source": source.as_subclass(Marked)})),
}


def is_plain(args: tuple[Any, ...], kwargs: dict[str, Any]) -> bool:
    """True for a call of tensors by position alone, whose replay begins with the first one."""
    return not kwargs and all(isinstance(value, torch.Tensor) for value in args)


def run_styles(styles: tuple[Style, ...], row: int = 5, calls: int = CALLS,
               can_replay: bool = False) -> tuple[list[int], int, dict[str, int], str]:
    """Call one model with each style in turn, row calls of each.

    With can_replay, each style gets a region from its first two forwards that the session records, and the calls wait for
    it.  So the count of the replays is the same on a slow host.

    Returns:
        The calls whose result differs from the one of the forward itself, the calls that a replay answered, the counts of
        the reasons, and the refusal of the session
    """
    torch.manual_seed(1)
    model, wrong = Net(), []
    # The recorded calls that each style still needs for its region.  A form begins with its second call.
    needed: dict[Style, int] = {}
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        for call in range(calls):
            style = styles[call // row % len(styles)]
            args, kwargs = style(torch.rand(SIZE, SIZE))
            needed[style] = needed.get(style, 2 if is_plain(args, kwargs) else 3) - 1
            result = model(*args, **kwargs)
            with ctx.unrecorded():
                if not torch.equal(result, Net.forward(model, *args, **kwargs)):
                    wrong.append(call)
            ctx.flush()
            if can_replay and needed[style] == 0:
                wait_for_regions(ctx, sum(calls_left <= 0 for calls_left in needed.values()))
        return wrong, ctx.replay_outcomes[ReplayOutcome.DONE], dict(ctx.replay_refusals), str(ctx.replay_refusal)


def judge_replayed() -> list[str]:
    """Judge each style of REPLAYED."""
    problems = []
    for name, style in REPLAYED.items():
        wrong, replays, reasons, refusal = run_styles((style,), can_replay=True)
        # Two calls form the region, one prepares the plan, and three are follows.
        if wrong or replays < CALLS - 8 or refusal != "None":
            problems.append(f"{name}: the calls {wrong} are wrong, {replays} of {CALLS} calls replay, and the reasons are "
                            f"{reasons} and {refusal!r}")
    return problems


def judge_turns() -> list[str]:
    """Judge the styles of TURNS in rows of 20 and of 1, and a usual style with another one from time to time.

    A form has a replay of its own, so no call of one form takes the plan of
    another one.  A plain call replays where it does with no other form, and each
    form replays after its first six calls.
    """
    def eager_calls(style: Style) -> int:
        """The calls of a style that run the forward.  A form begins at its second call."""
        return EAGER_CALLS + int(not is_plain(*style(torch.rand(SIZE, SIZE))))

    plain: Style = lambda source: ((source,), {})
    number, mask = REPLAYED["constants by name"], REPLAYED["by position and by name"]
    mixes: dict[str, tuple[tuple[Style, ...], int]] = {
        **{f"{name}, {row} in a row": (styles, row) for name, styles in TURNS.items() for row in (20, 1)},
        "plain calls and another form from time to time": ((plain,) * 9 + (number,), 1),
        "a form and a plain call from time to time": ((number,) * 9 + (plain,), 1),
        "four forms": ((plain, number, mask, REPLAYED["two names"]), 1)}
    problems = []
    for name, (styles, row) in mixes.items():
        calls = 100 if row == 1 else 2 * row * len(styles)
        wrong, replays, reasons, refusal = run_styles(styles, row, calls, can_replay=True)
        if wrong or replays < calls - sum(map(eager_calls, set(styles))):
            problems.append(f"{name}: the calls {wrong} are wrong, {replays} of {calls} calls replay, and the reasons are "
                            f"{reasons} and {refusal!r}")
    return problems


def judge_eager() -> list[str]:
    """Judge each style of EAGER, and a counter as an argument."""
    problems = []
    for name, (reason, style) in EAGER.items():
        wrong, replays, reasons, _ = run_styles((style,))
        if wrong or replays or not reasons.get(reason):
            problems.append(f"{name}: the calls {wrong} are wrong, {replays} calls replay, and the reasons are {reasons}")
    steps = iter(range(1000))
    wrong, replays, reasons, _ = run_styles((lambda source: ((source,), {"scale": next(steps)}),), calls=100)
    if wrong or replays or reasons.get("argument", 0) + reasons.get("pause", 0) < 100 - MOST_FORMS:
        problems.append(f"counter: the calls {wrong} are wrong, {replays} calls replay, and the reasons are {reasons}")
    return problems


class Mode(enum.Enum):
    """Two members with a number of their own, one of the class, and a dict as a value."""

    FAST = "fast"
    TABLE = {"scale": 2.0}


class Loose(enum.Enum):
    """An enum whose == calls two members equal."""

    FIRST = 1
    SECOND = 2

    def __eq__(self, other: object) -> bool:
        """Call each member equal."""
        return isinstance(other, Loose)

    __hash__ = enum.Enum.__hash__


class Loud(enum.Enum):
    """An enum that no code can compare or hash."""

    FIRST = 1
    SECOND = 2

    def __eq__(self, other: object) -> bool:
        """Refuse a compare."""
        raise ValueError("a compare")

    def __hash__(self) -> int:
        """Refuse a hash."""
        raise ValueError("a hash")


class Config(collections.namedtuple("Config", "width")):
    """A named tuple with a number of its class, and a __dict__ for more of them."""

    factor = 2.0


class LoudTuple(collections.namedtuple("LoudTuple", "width")):
    """A named tuple that no code can walk."""

    __slots__ = ()

    def __iter__(self) -> Iterator[Any]:
        """Refuse a walk."""
        raise ValueError("a walk")


class Reading(nn.Module):
    """A layer times a number that a function reads from a constant argument."""

    def __init__(self, read: Callable[[Any], float]) -> None:
        """Make the layer."""
        super().__init__()
        self.lin, self.read = nn.Linear(SIZE, SIZE), read

    def forward(self, source: torch.Tensor, mode: Any = None) -> torch.Tensor:
        """The layer times the number."""
        return self.lin(source) * self.read(mode)


class Changed(NamedTuple):
    """A constant whose state changes, or two constants that look equal.

    Attributes:
        read: What the forward reads from the constant
        first: The constant of the first calls
        change: What the program does after them
        second: The constant of the later calls, or None for the first one
        has_plan: True when the calls with the first constant replay
    """

    read: Callable[[Any], float]
    first: Any
    change: Callable[[], Any] = lambda: None
    second: Any = None
    has_plan: bool = True


CONFIG, MARKED_CONFIG = Config(1), Config(1)
MARKED_CONFIG.scale = 3.0
Mode.FAST.scale, Mode.factor = 2.0, 2.0
CHANGED: dict[str, Changed] = {
    "attribute of a member": Changed(lambda mode: mode.scale, Mode.FAST, lambda: setattr(Mode.FAST, "scale", 3.0)),
    "attribute of the class of a member": Changed(
        lambda mode: mode.factor, Mode.FAST, lambda: setattr(Mode, "factor", 3.0)),
    "dict in the value of a member": Changed(
        lambda mode: mode.value["scale"], Mode.TABLE, lambda: Mode.TABLE.value.update(scale=3.0)),
    "attribute of a member in a tuple": Changed(
        lambda modes: modes[0].scale, (Mode.FAST, 1), lambda: setattr(Mode.FAST, "scale", 5.0)),
    "two members that are equal": Changed(lambda mode: 2.0 if mode is Loose.FIRST else 3.0, Loose.FIRST, second=Loose.SECOND),
    "members that refuse a compare": Changed(lambda mode: 2.0 if mode is Loud.FIRST else 3.0, Loud.FIRST, second=Loud.SECOND),
    "the sign of NaN": Changed(lambda mode: math.copysign(1.0, mode), math.nan, second=-math.nan),
    "attribute of the class of a named tuple": Changed(
        lambda mode: mode.factor, CONFIG, lambda: setattr(Config, "factor", 3.0), has_plan=False),
    "attribute of a named tuple": Changed(
        lambda mode: getattr(mode, "scale", 1.0), CONFIG, lambda: setattr(CONFIG, "scale", 3.0), has_plan=False),
    "equal named tuples": Changed(lambda mode: getattr(mode, "scale", 1.0), Config(1), second=MARKED_CONFIG, has_plan=False),
    "named tuple that refuses a walk": Changed(
        lambda mode: mode.width, LoudTuple(1.0), second=LoudTuple(2.0), has_plan=False),
}


def judge_changed() -> list[str]:
    """Call with a constant, let its state change or take another one, and compare each result with the one of the forward."""
    problems = []
    for name, case in CHANGED.items():
        torch.manual_seed(1)
        model, wrong, before = Reading(case.read), [], 0
        with CrucibleNative() as ctx, torch.no_grad():
            ctx.enable_region_replay(model)
            for call in range(24):
                if call == 12:
                    before = ctx.replay_outcomes[ReplayOutcome.DONE]
                    case.change()
                mode = case.first if call < 12 or case.second is None else case.second
                source = torch.rand(SIZE, SIZE)
                result = model(source, mode=mode)
                with ctx.unrecorded():
                    if not torch.equal(result, model.lin(source) * case.read(mode)):
                        wrong.append(call)
                ctx.flush()
        if wrong or (before > 0) != case.has_plan:
            problems.append(f"{name}: the calls {wrong} are wrong, and {before} calls replay before the change")
    return problems


def count_searches() -> Any:
    """Count the searches for the form of a call (CallForms.find_call) in a with block."""
    forms = call_form.CallForms
    return mock.patch.object(forms, "find_call", autospec=True, side_effect=forms.find_call)


def judge_misses() -> list[str]:
    """Pass another constant or no constant in each call, and count the replays that begin and the searches.

    Such a call must cost what it costs with no form, so no replay begins, and
    the search for a form pauses.
    """
    steps, problems, calls = itertools.count(), [], 1000
    values: dict[str, Callable[[], Any]] = {
        "counter": lambda: next(steps), "long tuple": lambda: (*range(64), next(steps)), "list": lambda: [1, 2],
        "large bytes": lambda: bytes(4096), "named tuple": lambda: CONFIG, "counter in a tuple": lambda: (next(steps), 1)}
    for name, give in values.items():
        model = Reading(lambda mode: 1.0)
        with CrucibleNative() as ctx, torch.no_grad(), count_searches() as search:
            ctx.enable_region_replay(model)
            source = torch.rand(SIZE, SIZE)
            for _ in range(calls):
                model(source, mode=give())
            begun, searches = len(ctx._live_forwards()) - 1, search.call_count
        if begun or searches > most_asked(calls):
            problems.append(f"{name}: {begun} replays begin after {searches} searches, of at most {most_asked(calls)}")
    return problems


class Decoding(nn.Module):
    """A layer that takes a cache as a decoder does, and whose result does not depend on it."""

    def __init__(self) -> None:
        """Make the layer."""
        super().__init__()
        self.lin = nn.Linear(SIZE, SIZE)

    def forward(self, source: torch.Tensor, mode: float, cache: Any, other: Any) -> torch.Tensor:
        """The layer."""
        return self.lin(source) * mode


def judge_objects() -> list[str]:
    """Run a decode in rounds: one call with None in the place of the cache, and then calls with a cache.

    The names are the same in each call.  The call with None replays, and the
    calls with a cache keep their pause over it.  In the second program the
    class of the cache and its place change from call to call.
    """
    problems, rounds, steps = [], 64, 31
    programs: dict[str, Callable[[int], dict[str, Any]]] = {
        "one class": lambda step: {"mode": 2.0, "cache": [step], "other": None},
        "other classes and places": lambda step: {"mode": 2.0, "cache": None, "other": None} | (
            {"cache": [step]} if step % 3 == 0 else {"cache": {step: step}} if step % 3 == 1 else {"other": [step]})}
    for name, give in programs.items():
        model = Decoding()
        with CrucibleNative() as ctx, torch.no_grad(), count_searches() as search:
            ctx.enable_region_replay(model)
            source, wrong = torch.rand(SIZE, SIZE), 0
            for _ in range(rounds):
                results = [model(source, mode=2.0, cache=None, other=None)]
                # The plan needs the region that the background thread builds.
                ctx.flush()
                results += [model(source, **give(step)) for step in range(steps)]
                with ctx.unrecorded():
                    wrong += sum(not torch.equal(result, results[0]) for result in results[1:])
            replays, searches = ctx.replay_outcomes[ReplayOutcome.DONE], search.call_count
        most = most_asked(rounds * steps) + most_asked(rounds)
        if wrong or replays < rounds // 2 or searches > most:
            problems.append(f"{name}: {wrong} results are wrong, {replays} of {rounds} calls with None replay, and "
                            f"{searches} calls search for a form, of at most {most}")
    return problems


def judge_mixed() -> list[str]:
    """Call a model with a constant and with another kind of argument in turns, and count the replays of the constant.

    A call that no form takes says nothing about the calls with a constant in
    the same place, and neither does a row of calls with a counter.
    """
    problems, source = [], torch.rand(SIZE, SIZE)
    # Each program: the calls of one round, each with its arguments and whether it can replay, and the rounds.
    programs: dict[str, tuple[list[tuple[tuple[Any, ...], dict[str, Any], bool]], int]] = {
        "a tuple and a list": ([((), {"scale": (2, 2)}, True), ((), {"scale": [2, 2]}, False)], 1000),
        "a size and a list by position": ([((None, torch.Size([2])), {}, True), ((None, [2]), {}, False)], 1000),
        "a member of an enum and a dict": ([((), {"scale": Mode.FAST}, True), ((), {"scale": {}}, False)], 1000),
        "one list in ten": ([((), {"scale": (2, 2)}, True)] * 9 + [((), {"scale": [2, 2]}, False)], 200),
        "None after a counter": ([((), {"scale": float(step)}, False) for step in range(3, 603)]
                                 + [((), {"scale": None}, True)] * 400, 6),
    }
    for name, (calls, rounds) in programs.items():
        model = Net()
        with CrucibleNative() as ctx, torch.no_grad():
            ctx.enable_region_replay(model)
            with ctx.unrecorded():
                wanted = model.lin(source)
            wrong = 0
            for _ in range(8):
                # The plan needs the region that the background thread builds.
                model(source, *calls[-1][0], **calls[-1][1]) if calls[-1][2] else model(source, *calls[0][0], **calls[0][1])
                ctx.flush()
            before = ctx.replay_outcomes[ReplayOutcome.DONE]
            for args, kwargs, _ in calls * rounds:
                result = model(source, *args, **kwargs)
                if type(kwargs.get("scale")) is not float:
                    with ctx.unrecorded():
                        wrong += not torch.equal(result, wanted)
            replays = ctx.replay_outcomes[ReplayOutcome.DONE] - before
        # The follows take one call in 128, and a pause of a counter can pass over some calls with None after it.
        most = rounds * sum(can_replay for *_, can_replay in calls)
        if wrong or replays < (most // 2 if name == "None after a counter" else most * 9 // 10):
            problems.append(f"{name}: {replays} of {most} calls replay, and {wrong} results are wrong")
    return problems


def judge_skipped() -> list[str]:
    """Call a model in a running pause of its calls with a cache, and count the calls that the pause takes.

    A call that differs in one thing is no call of the pause, and each result is right.
    """
    problems, kept, source = [], [], torch.rand(SIZE, SIZE)
    model, make = Decoding(), call_form.CallForms
    given = {"mode": 2.0, "cache": [1], "other": None}

    def keep_forms(*args: Any) -> call_form.CallForms:
        """Make the forms of the model, and keep them."""
        kept.append(make(*args))
        return kept[-1]

    def call_elsewhere() -> None:
        """Call the model on another thread."""
        with torch.no_grad():
            threads.append(model(source, **given))

    def call_with_grad() -> torch.Tensor:
        """Call the model with grad mode."""
        with torch.enable_grad():
            return model(source, **given).detach()

    threads: list[torch.Tensor] = []
    # Each call, and whether the pause takes it.
    calls: dict[str, tuple[Callable[[], Any], bool]] = {
        "the same names and a list": (lambda: model(source, **given), True),
        "an object of another class": (lambda: model(source, **{**given, "cache": {1: 1}}), True),
        "None in the place of the object": (lambda: model(source, **{**given, "cache": None}), False),
        "another order of the names": (lambda: model(source, cache=[1], mode=2.0, other=None), False),
        "a name less": (lambda: model(source, 2.0, cache=[1], other=None), False),
        "grad mode": (call_with_grad, False),
        "another thread": (lambda: run_thread(call_elsewhere) or threads.pop(), False),
    }
    with CrucibleNative() as ctx, torch.no_grad(), mock.patch.object(crucible_native, "CallForms", keep_forms):
        ctx.enable_region_replay(model)
        while kept[0].running[0] is None or kept[0].running[0].of_objects.to_skip < 2 * len(calls):
            model(source, **given)
        pause = kept[0].running[0].of_objects
        with ctx.unrecorded():
            wanted = model.lin(source) * 2.0
        for name, (call, is_taken) in calls.items():
            before = pause.to_skip
            result = call()
            with ctx.unrecorded():
                if pause.to_skip != before - is_taken or not torch.equal(result, wanted):
                    problems.append(f"{name}: the pause takes {before - pause.to_skip} calls, and the result is right: "
                                    f"{torch.equal(result, wanted)}")
        module, here = ctx._dispatch.replay_module(), threading.get_ident()
        with torch.enable_grad():
            has_grad = module.runs_unseen(here)
        torch._C._dispatch_tls_set_dispatch_key_included(ctx._dispatch_key, True)
        is_seen = module.runs_unseen(here)
        torch._C._dispatch_tls_set_dispatch_key_included(ctx._dispatch_key, False)
        found = module.runs_unseen(here), is_seen, module.runs_unseen(here + 1), has_grad
        if found != (True, False, False, False):
            problems.append(f"the module tells of the thread {found}")
        with contextlib.suppress(TypeError):
            module.runs_unseen("a text")
            problems.append("runs_unseen takes a text")
    return problems


def run_thread(call: Callable[[], None]) -> None:
    """Run a function on another thread to its end."""
    thread = threading.Thread(target=call)
    thread.start()
    thread.join()


def most_asked(calls: int) -> int:
    """The most of these calls that come outside of a pause when no replay answers one.  Each pause is two times as long
    as the one before."""
    return MISSES_TO_PAUSE + MISSES_BETWEEN_PAUSES * (calls // MISSES_BETWEEN_PAUSES).bit_length()


class Clocked(nn.Module):
    """A layer that reads a clock while reads_clock is True."""

    def __init__(self) -> None:
        """Make the layer."""
        super().__init__()
        self.lin, self.reads_clock = nn.Linear(SIZE, SIZE), False

    def forward(self, source: torch.Tensor, flag: bool = False) -> torch.Tensor:
        """The layer."""
        if self.reads_clock:
            time.time()
        result = self.lin(source)
        return result if flag else result + 1.0


def judge_paused() -> list[str]:
    """Make calls of one form that no plan answers for a reason of their own, and then usual ones with the same form.

    Most of the first calls must run with no search, no record and no trace.  A
    pause is no longer than the calls before it, so the later calls replay after
    at most as many calls and one window between two pauses.
    """
    problems, calls = [], 600
    for name in ("a clock", "another shape in each call", "autocast"):
        torch.manual_seed(1)
        model, wrong = Clocked(), []
        with CrucibleNative() as ctx, torch.no_grad():
            ctx.enable_region_replay(model)

            def call_model(rows: int) -> None:
                """Call the model by name with this count of rows, and compare the result."""
                source = torch.rand(rows, SIZE)
                result = model(source, flag=True)
                with ctx.unrecorded():
                    if not torch.equal(result, model.lin(source)):
                        wrong.append(rows)
                ctx.flush()

            model.reads_clock = name == "a clock"
            with torch.autocast("cpu", torch.bfloat16, enabled=name == "autocast"):
                for call in range(calls):
                    call_model(call + 1 if name == "another shape in each call" else SIZE)
            model.reads_clock = False
            paused = ctx.replay_refusals.get("pause", 0)
            before = ctx.replay_outcomes[ReplayOutcome.DONE]
            for call in range(calls + 2 * MISSES_BETWEEN_PAUSES):
                call_model(SIZE)
            replays = ctx.replay_outcomes[ReplayOutcome.DONE] - before
        if wrong or before or paused < calls - most_asked(calls) or not replays:
            problems.append(f"{name}: {len(wrong)} calls are wrong, {before} calls replay before the reason ends and "
                            f"{replays} after it, and {paused} of {calls} calls run in a pause")
    return problems


# The rows of the source in each call of a program, the place of the first replay of its plain calls, or None for a
# program that no plan can answer, and the calls up to it after which the background thread gives another region.  A plan
# needs two calls in a row with one shape.
SHAPES: dict[str, tuple[Callable[[int], tuple[int, int]], int | None, tuple[int, ...]]] = {
    "one shape": (lambda call: (4, 1), 5, (1,)),
    "two shapes, five calls of each": (lambda call: (4 + call // 5 % 2, 1), 14, (1, 7, 10)),
    "nine calls of one shape and one of another": (lambda call: (4 + (call % 10 == 9), 1), 5, (1,)),
    "three shapes in turns": (lambda call: (4 + call % 3, 1), None, ()),
    "ten shapes in turns": (lambda call: (4 + call % 10, 1), None, ()),
    "forty shapes in turns": (lambda call: (4 + call % 40, 1), None, ()),
}


def judge_tries() -> list[str]:
    """Count the walks of the state, which each try of a plan starts with, in programs with other shapes.

    A program that gives another shape in each call never gets a plan, so it must pay for no try.  By name it records no
    call either after its first pause.  The other programs get their first replay after a fixed count of calls.  The first
    call of a form waits, so a call by name replays one call later.
    """
    problems = []

    def run_program(shape_of: Callable[[int], tuple[int, int]], calls: int, is_by_name: bool,
                    region_calls: tuple[int, ...] = ()) -> tuple[list[int], int | None, int]:
        """The places of the walks, the place of the first replay or None, and the place of the last recorded call that no
        plan answered.  The program waits for another region after each call of region_calls."""
        torch.manual_seed(1)
        model, places, first, last_recorded, region = Clocked(), [], None, 0, 0
        history = crucible_native.InputHistory
        with (CrucibleNative() as ctx, torch.no_grad(),
              mock.patch.object(crucible_native, "ReplayPins", wraps=crucible_native.ReplayPins) as walk,
              mock.patch.object(history, "_note_recorded", autospec=True, side_effect=history._note_recorded) as record):
            ctx.enable_region_replay(model)
            for call in range(calls):
                source = torch.zeros(*shape_of(call), SIZE)
                before = walk.call_count, ctx.replay_outcomes[ReplayOutcome.DONE], record.call_count
                model(source=source, flag=True) if is_by_name else model(source)
                places += [call] * (walk.call_count - before[0])
                if first is None and ctx.replay_outcomes[ReplayOutcome.DONE] != before[1]:
                    first = call
                if record.call_count != before[2]:
                    last_recorded = call
                ctx.flush()
                if call in region_calls:
                    region = wait_for_other_region(ctx, region)
        return places, first, last_recorded

    for is_by_name in (False, True):
        way = "by name" if is_by_name else "by position"
        for name, (shape_of, expected, region_calls) in SHAPES.items():
            # A form begins with its second call, so its first region comes one call later.
            region_calls = tuple(call + (is_by_name and call == 1) for call in region_calls)
            places, first, last_recorded = run_program(shape_of, 60 if expected is not None else 3000, is_by_name, region_calls)
            wanted = expected if expected is None or not is_by_name else expected + (name != "two shapes, five calls of each")
            if first != wanted or (expected is None and (places or is_by_name and last_recorded > MISSES_TO_PAUSE)):
                problems.append(f"{name}, {way}: the first replay is at {first} and not at {wanted}, the walks are at "
                                f"{places[-5:]}, and the last recorded call is {last_recorded}")
        # Ten usual calls leave a region, and then no shape comes a second time.  The first other shape gets a trace,
        # because its forward could write a state of the program (RegionInputs).
        places, _, last_recorded = run_program(
            lambda call: (4, 1) if call < 10 else (call // 200 + 5, call % 200 + 1), 25_000, is_by_name)
        if any(place > 10 for place in places) or (is_by_name and last_recorded > 10 + MISSES_TO_PAUSE):
            problems.append(f"25,000 shapes after a usual one, {way}: the walks are at {places[-5:]}, and the last recorded "
                            f"call is {last_recorded}")
    return problems


def judge_places() -> list[str]:
    """Let the forms of one model take each number of a session, and then wrap another model.

    The plain calls of a model come first, so the oldest form gives its number
    back.  A form that finds no number runs eagerly, and it collects no garbage.
    """
    first, second, problems = Reading(float), Reading(lambda mode: 2.0), []

    def count_whole() -> int:
        """The collections of all objects.  The walk of a plan collects the young ones alone."""
        return sum(call.args != (0,) for call in collect.call_args_list)

    with (mock.patch.object(crucible_native, "MOST_WRAPPED_MODELS", 4), CrucibleNative() as ctx, torch.no_grad(),
          mock.patch.object(crucible_native.gc, "collect", wraps=gc.collect) as collect):
        ctx.enable_region_replay(first)

        def count_replays(model: Reading, numbers: Sequence[Any]) -> list[int]:
            """Call the model with each number ten times in turns, and give the replays of each number."""
            replays = dict.fromkeys(numbers, 0)
            for number in numbers * 10:
                before, source = ctx.replay_outcomes[ReplayOutcome.DONE], torch.rand(SIZE, SIZE)
                result = model(source) if number is None else model(source, mode=number)
                replays[number] += ctx.replay_outcomes[ReplayOutcome.DONE] - before
                with ctx.unrecorded():
                    if not torch.equal(result, model.lin(source) * model.read(number)):
                        problems.append(f"a call with {number} gives a wrong result")
                ctx.flush()
            return list(replays.values())

        forms = count_replays(first, (2.0, 3.0, 4.0, 5.0))
        if not all(forms[:3]) or forms[3] or count_whole():
            problems.append(f"the forms replay {forms} times, and the count of the whole collections is {count_whole()}")
        ctx.enable_region_replay(second)
        plain, left = count_replays(second, (None,)), count_replays(first, (2.0, 3.0, 4.0))
        if not plain[0] or left[0] or not all(left[1:]):
            problems.append(f"the plain calls replay {plain} times, and the forms after it {left} times")
    return problems


def judge_replaced() -> list[str]:
    """Spend each place of a form in a warm-up, and look that a later form takes one, and that this has an end."""
    model, problems, numbers = Reading(float), [], [float(number) for number in range(3 * MOST_FORMS)]
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)

        def count_replays(number: float, calls: int) -> int:
            """Call the model some times in a row with one number, and give the replays."""
            before = ctx.replay_outcomes[ReplayOutcome.DONE]
            for call in range(calls):
                source = torch.rand(SIZE, SIZE)
                result = model(source, mode=number)
                with ctx.unrecorded():
                    if not torch.equal(result, model.lin(source) * number):
                        problems.append(f"a call with {number} gives a wrong result")
                ctx.flush()
                if call == 2 and number < 2 * MOST_FORMS:
                    # A form begins with its second call, and the eighth one is its first replay.
                    wait_for_other_region(ctx)
            return ctx.replay_outcomes[ReplayOutcome.DONE] - before

        replays = [count_replays(number, 8) for number in numbers]
        if not all(replays[:2 * MOST_FORMS]) or any(replays[2 * MOST_FORMS:]):
            problems.append(f"the forms replay {replays} times")
        if len(ctx._live_forwards()) != 1 + MOST_FORMS or ctx.replay_counts()["plans"] != MOST_FORMS:
            problems.append(f"{len(ctx._live_forwards())} replays and {ctx.replay_counts()['plans']} plans are left")
    return problems


class Giving(nn.Module):
    """A layer that gives its argument back."""

    def __init__(self) -> None:
        """Make the layer."""
        super().__init__()
        self.lin = nn.Linear(SIZE, SIZE)

    def forward(self, source: torch.Tensor, *, mask: torch.Tensor, flag: bool = False) -> tuple[Any, ...]:
        """The argument, a constant and the layer."""
        return mask, flag, self.lin(source) * mask


def judge_returned() -> list[str]:
    """Look that an argument by name comes back as the same object."""
    model, replays, wrong = Giving(), 0, []
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        for call in range(CALLS):
            source, mask = torch.rand(SIZE, SIZE), torch.rand(SIZE, SIZE)
            given, flag, result = model(source, flag=True, mask=mask)
            with ctx.unrecorded():
                if given is not mask or flag is not True or not torch.equal(result, model.lin(source) * mask):
                    wrong.append(call)
            ctx.flush()
        replays = ctx.replay_outcomes[ReplayOutcome.DONE]
    return [] if replays and not wrong else [f"the calls {wrong} are wrong, and {replays} calls replay"]


def judge_outside() -> list[str]:
    """Judge calls that no replay answers, between calls of a usual form that replay."""
    torch.manual_seed(1)
    model, problems = Net(), []
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)

        def warm() -> int:
            """Make some usual calls, and give the count of the replays."""
            before = ctx.replay_outcomes[ReplayOutcome.DONE]
            for _ in range(12):
                model(source=torch.rand(SIZE, SIZE), flag=None)
                ctx.flush()
            return ctx.replay_outcomes[ReplayOutcome.DONE] - before

        counts = [warm()]
        source = torch.rand(SIZE, SIZE)
        with torch.enable_grad():
            result = model(source=source, flag=None)
        if result.grad_fn is None:
            problems.append("a call in grad mode gives a result with no graph")
        counts.append(warm())
        results: list[torch.Tensor] = []

        def run_calls() -> None:
            """Make as many calls as two rows up to a pause have."""
            with torch.no_grad():
                results.extend(model(source=source, flag=None) for _ in range(2 * MISSES_TO_PAUSE))

        thread = threading.Thread(target=run_calls)
        thread.start()
        thread.join()
        with ctx.unrecorded():
            if len(results) != 2 * MISSES_TO_PAUSE or any(
                    not torch.equal(result, Net.forward(model, source)) for result in results):
                problems.append("a call on another thread gives another result")
        counts.append(warm())
        if ctx.replay_refusals.get("other thread") != len(results) or "pause" in ctx.replay_refusals:
            problems.append(f"the calls on another thread leave the counts {dict(ctx.replay_refusals)}")
        for name in ("source", "flag"):
            try:
                model(source, None, 1.0, None, **{name: None})
                problems.append(f"a second value for {name} gives no error")
            except TypeError as error:
                if "multiple values" not in str(error):
                    problems.append(f"a second value for {name} gives the error {error}")
        counts.append(warm())
    return problems if all(counts) else [*problems, f"the usual calls replay {counts} times between the others"]


def judge_ended() -> list[str]:
    """End the replays of the forms of a model with its wrap, with the model itself and with the session."""
    styles, problems = (REPLAYED["by position"], REPLAYED["by name"], REPLAYED["constants by name"]), []

    def warm(ctx: CrucibleNative, model: nn.Module) -> int:
        """Make some calls of each style, and give the count of the plans."""
        for call in range(8 * len(styles)):
            args, kwargs = styles[call % len(styles)](torch.rand(SIZE, SIZE))
            model(*args, **kwargs)
            ctx.flush()
        return ctx.replay_counts()["plans"]

    model, dropped = Net(), Net()
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        counts = [warm(ctx, model)]
        ctx.disable_region_replay(model)
        counts.append(ctx.replay_counts()["plans"])
        ctx.enable_region_replay(model)
        counts.append(warm(ctx, model))
        ctx.enable_region_replay(dropped)
        counts.append(warm(ctx, dropped))
        held = weakref.ref(dropped)
        del dropped
        gc.collect()
        # The next call of this thread ends the plans of a model that is gone.
        counts.append(warm(ctx, model))
    counts.append(ctx.replay_counts()["plans"])
    if counts != [3, 0, 3, 6, 3, 0]:
        problems.append(f"the plans are {counts}")
    if held() is not None:
        problems.append("the replays of the forms hold a model that the program dropped")
    if "forward" in vars(model):
        problems.append("the model keeps a forward of the session")
    return problems


class Output(collections.OrderedDict):
    """The usual output class of a library."""

    def __init__(self, **items: Any) -> None:
        """Keep each item that is not None, and each one as an attribute."""
        super().__init__({name: item for name, item in items.items() if item is not None})
        for name, item in items.items():
            setattr(self, name, item)


class Decoder(nn.Module):
    """A small decoder with the arguments of a model of a library."""

    def __init__(self) -> None:
        """Make the layers."""
        super().__init__()
        self.embed, self.mix, self.head = nn.Embedding(11, SIZE), nn.Linear(SIZE, 3 * SIZE), nn.Linear(SIZE, 11)

    def forward(self, input_ids: torch.Tensor | None = None, attention_mask: torch.Tensor | None = None,
                use_cache: bool | None = None, output_hidden_states: bool = False, return_dict: bool = True) -> Any:
        """The logits, with the keys and the values and the hidden states when the call asks for them."""
        hidden = self.embed(input_ids)
        query, key, value = self.mix(hidden).chunk(3, dim=-1)
        mask = None if attention_mask is None else attention_mask[:, None, :].bool()
        state = hidden + nn.functional.scaled_dot_product_attention(query, key, value, attn_mask=mask)
        cache = ((key, value),) if use_cache else None
        states = (hidden, state) if output_hidden_states else None
        logits = self.head(state)
        return Output(logits=logits, past_key_values=cache, hidden_states=states) if return_dict else (logits, cache, states)


def values_of(result: Any) -> Any:
    """The classes and the numbers of a result.  Linear in its parts."""
    if isinstance(result, torch.Tensor):
        return result.tolist()
    if isinstance(result, dict):
        return type(result).__name__, [(name, values_of(item)) for name, item in result.items()], sorted(vars(result))
    return type(result).__name__, [values_of(item) for item in result] if isinstance(result, tuple) else result


def judge_library() -> list[str]:
    """Judge the decoder with the calls of a library."""
    ids, mask = (lambda: torch.randint(0, 11, (2, 6))), torch.ones(2, 6, dtype=torch.long)
    styles: dict[str, Callable[[], dict[str, Any]]] = {
        "with a mask": lambda: {"input_ids": ids(), "attention_mask": mask.clone(), "use_cache": True},
        "with no mask": lambda: {"input_ids": ids(), "attention_mask": None, "output_hidden_states": True},
        "with a tuple": lambda: {"input_ids": ids(), "use_cache": False, "return_dict": False},
    }
    problems = []
    for name, style in styles.items():
        torch.manual_seed(1)
        model, wrong = Decoder(), []
        with CrucibleNative() as ctx, torch.no_grad():
            ctx.enable_region_replay(model)
            for call in range(CALLS):
                kwargs = style()
                result = model(**kwargs)
                with ctx.unrecorded():
                    if values_of(result) != values_of(Decoder.forward(model, **kwargs)):
                        wrong.append(call)
                # A form begins with its second call, and two recorded calls give its region.
                wait_for_regions(ctx, int(call >= 2))
            replays, refusal = ctx.replay_outcomes[ReplayOutcome.DONE], str(ctx.replay_refusal)
        if wrong or replays < CALLS - 8:
            problems.append(f"{name}: the calls {wrong} are wrong, {replays} of {CALLS} calls replay, and the refusal is "
                            f"{refusal!r}")
    return problems


CASES: dict[str, Callable[[], list[str]]] = {
    "replayed": judge_replayed,
    "turns": judge_turns,
    "eager": judge_eager,
    "changed": judge_changed,
    "misses": judge_misses,
    "objects": judge_objects,
    "mixed": judge_mixed,
    "skipped": judge_skipped,
    "paused": judge_paused,
    "tries": judge_tries,
    "places": judge_places,
    "replaced": judge_replaced,
    "returned": judge_returned,
    "outside": judge_outside,
    "ended": judge_ended,
    "library": judge_library,
}


def main(names: list[str]) -> int:
    """Run the named cases, the cases of a part, or each case (run_cases)."""
    torch.set_num_threads(1)
    return run_cases("test_call_forms", CASES, names)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

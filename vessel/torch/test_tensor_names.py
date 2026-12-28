#!/usr/bin/env python3
"""A forward that asks a tensor for a name which no plan keeps gets no replay, by each way to read the name.

The trace of the pins (ForwardTrace of replay_pins.py) hears the names from the
reader (name_reader.h), and it judges each call.  tensor_names.py holds the
known names.

    stopped    an error between the start of the reader and the next line, an error
               at the start of the end, and a forward that clears gc.callbacks
               leave no reader in the classes
    interrupted an error at each call of the start and the end of a trace, as one of a
               signal handler, leaves no part behind, and the next calls are right
    no code    a trace runs no code of the program: no attribute, no compare and no
               hash of its objects and of its classes, and no __torch_function__ of
               a class of tensors and of a mode, for a tensor that the pins hold,
               for one that they do not hold and for one that the forward makes
    lines      only code of the program gives an event for its lines, also when code of
               a library starts it, and the end of the trace leaves none behind
    quiet      the short way of a call says that no judge finds anything only when the
               judges find nothing: for each function of C and of Python of torch, of
               the builtins and of some modules, with each kind of first argument, in
               code of a library and of the program
    kept facts the facts of a function of C hold the function, and none of one that is
               bound to an object of the program.  A new __module__ counts at once
    life       a class that the forward makes ends with it, and a function that is a new
               object at each access takes no place of the facts
    namespaces the sorted names of a code object are the ones that it reads, and the
               walk through the namespaces finds each module and each class that a
               name gives
    modules    the trace knows the module of a function of each kind
    kept       a traced forward leaves no tensor alive in a cache
    pace       a forward that makes a class in each call and changes its sizes in turn
               is traced less and less often
    direct     a forward that reads a fact with no slot, by a descriptor, by super()
               or by object.__getattribute__, gets a refusal, also when a function
               of C calls the reader.  The same forms of a known name replay
    fork       the child of a fork in a trace has each class as before
    unseen     a forward that takes the reader out of the class gets no plan, and
               so does one that makes a class of tensors, also when Python frees
               the class before the end of the forward
    try again  a trace that missed a name gives no plan, and the next one can give
               one, because another thread can make a class of tensors
    new name   a forward that asks for a name that no table holds gets a refusal
               with the name and the line, and so does one that gives a tensor to
               such a function in a list or by a keyword, also when the function has
               no signature.  A name of the metaclass is no such name
    recorder   the questions of the trace itself do not count as reads of the
               forward
    fallback   with no reader, the names in the code of the program decide
    usual      a transformer block, a residual block of convolutions, a loop of an
               LSTM cell and a forward that sets grad mode replay

Usage:
    python test_tensor_names.py [CASE ...]

Exit 0 when each case passes, 1 otherwise.
"""

from __future__ import annotations

import builtins
import contextlib
import dis
import functools
import gc
import itertools
import math
import operator
import os
import random
import sys
import threading
import time
import types
import weakref
from collections.abc import Callable, Iterator
from pathlib import Path
from typing import Any

import torch
from torch import nn

sys.path.insert(0, str(Path(__file__).resolve().parent))

from case_runner import run_cases
from crucible_native import CrucibleNative, ReplayOutcome, VerifyPace, _DispatchLib
from replay_pins import (_CALL_FACTS, ForwardTrace, NameRecorder, ReadKind, ReplayPins, _facts_of, _module_of,
                         _names_of, _read_namespaces, is_library_code, reads_of)
from test_name_reader import CALLS, CLASSES, WIDTH, fields_of, module, warm_classes


class Stop(Exception):
    """An error of a signal handler."""


class Stopping:
    """The replay module, whose read_names starts the reader and then raises, as a signal handler can."""

    def __getattr__(self, name: str) -> Any:
        """The entry of the module."""
        return getattr(module(), name)

    def read_names(self, *args: Any) -> bool:
        """Start the reader, and raise."""
        module().read_names(*args)
        raise Stop


@contextlib.contextmanager
def patched(owner: Any, name: str, value: Any) -> Iterator[None]:
    """Give an object another attribute for a block."""
    kept = getattr(owner, name)
    setattr(owner, name, value)
    try:
        yield
    finally:
        setattr(owner, name, kept)


def judge_stopped() -> list[str]:
    """Stop the start and the end of a trace, and look at the classes, at the tool ids and at the callbacks."""
    problems = []
    before, callbacks = warm_classes(), list(gc.callbacks)

    def compare(way: str) -> None:
        """Compare the state of the process with the first one."""
        tools = [sys.monitoring.get_tool(tool) for tool in (3, 4)]
        if [fields_of(cls) for cls in CLASSES] != before or tools != [None, None] or gc.callbacks != callbacks:
            problems.append(f"{way}: a class holds other fields, the tools are {tools}, or a callback stays")

    try:
        with ForwardTrace(lambda: 0, Stopping()):
            problems.append("the start raises no error")
    except Stop:
        pass
    compare("an error after the start of the reader")

    def stop(*_: object) -> None:
        """Raise at once, as a signal handler that runs at the start of the end."""
        raise Stop

    model = nn.Sequential(nn.Linear(WIDTH, WIDTH), nn.ReLU())
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        stops = 0
        with patched(ForwardTrace, "__exit__", stop):
            for _ in range(CALLS):
                try:
                    model(torch.rand(4, WIDTH))
                except Stop:
                    stops += 1
                    if fields_of(torch.Tensor)[0] != before[0][0]:
                        problems.append("an error at the start of the end leaves the reader in the class")
                ctx.flush()
        if stops == 0:
            problems.append("no trace ends with the error")
    kept = list(gc.callbacks)
    try:
        with ForwardTrace(lambda: 0, module()) as trace:
            gc.callbacks.clear()
    finally:
        gc.callbacks[:] = kept
    if not trace.missed_names:
        problems.append("a trace with no look at the collections tells no miss")
    if fields_of(torch.Tensor)[0] != before[0][0]:
        problems.append("a forward that clears gc.callbacks leaves the reader in the class")
    if module().end_names(1.5) is not False:
        problems.append("an object that is no integer is the key of a trace")
    return problems


class Scaled(nn.Module):
    """A layer times a number that the program changes, whose name the forward computes."""

    def __init__(self) -> None:
        """Make the layer."""
        super().__init__()
        self.lin, self.scale0 = nn.Linear(WIDTH, WIDTH), 1.0

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Run the layer."""
        return self.lin(source) * getattr(self, f"scale{len(self._modules) - 1}")


# The functions that start and end the parts of a traced forward.
PARTS = frozenset({"verify", "install", "remove", "__enter__", "__exit__", "end", "read_generator"})


def judge_interrupted() -> list[str]:
    """Raise an error at each place of the start and of the end of a trace where Python can run a signal handler: at the
    start of a function, and after a call of C."""
    model, problems = Scaled(), []
    readers, slot, callbacks = (builtins.getattr, builtins.hasattr), fields_of(torch.Tensor)[0], list(gc.callbacks)
    left = [0]

    def count(frame: types.FrameType, event: str, _value: Any) -> None:
        """Raise at the last place."""
        if event in ("call", "c_return") and frame.f_code.co_name in PARTS:
            left[0] -= 1
            if left[0] == 0:
                raise Stop

    def is_right(ctx: CrucibleNative) -> bool:
        """Call the model on a new input, and compare the result with the one of its own forward."""
        source = torch.rand(4, WIDTH)
        result = model(source)
        with ctx.unrecorded():
            return torch.equal(result, Scaled.forward(model, source))

    with CrucibleNative() as ctx, torch.no_grad(), patched(VerifyPace, "should_verify", lambda _pace, _region: True):
        ctx.enable_region_replay(model)
        for _ in range(CALLS):
            is_right(ctx)
            ctx.flush()
        place, stops = 0, 1
        while stops == 1 and place < 2000:
            place, stops = place + 1, 0
            left[0] = place
            model.scale0 += 1.0
            sys.setprofile(count)
            try:
                model(torch.rand(4, WIDTH))
            except Stop:
                stops = 1
            finally:
                sys.setprofile(None)
            state = ((builtins.getattr, builtins.hasattr) == readers, fields_of(torch.Tensor)[0] == slot,
                     gc.callbacks == callbacks, [sys.monitoring.get_tool(tool) for tool in (3, 4)] == [None, None])
            model.scale0 += 1.0
            if not all(state) or not is_right(ctx) or not is_right(ctx):
                problems.append(f"an error at the place {place} leaves (getattr, slot, callback, tool) {state}, or a "
                                f"wrong result")
        before = ctx.replay_outcomes[ReplayOutcome.DONE]
        is_right(ctx), is_right(ctx)
        if place < 20 or ctx.replay_outcomes[ReplayOutcome.DONE] == before or ctx.replay_refusal is not None:
            problems.append(f"{place} places got the error, and the model does not replay after them: "
                            f"{ctx.replay_refusal}")
    return problems


RAN: list[str] = []


def note(name: str) -> None:
    """Keep that code of the program ran."""
    RAN.append(name)


class Watching(type):
    """A metaclass that keeps each question about its classes."""

    def __getattribute__(cls, name: str) -> Any:
        """Keep the name."""
        note(f"class {name}")
        return super().__getattribute__(name)

    def __eq__(cls, other: object) -> bool:
        """Keep the compare."""
        note("class ==")
        return cls is other

    def __hash__(cls) -> int:
        """Keep the hash."""
        note("class hash")
        return type.__hash__(cls)

    def __bool__(cls) -> bool:
        """Keep the truth value."""
        note("class bool")
        return True


class Watched(metaclass=Watching):
    """A callable object that keeps each question about it, and that raises an error for an absent name."""

    def __init__(self) -> None:
        """Set one value."""
        self.scale = 2.0

    def __getattribute__(self, name: str) -> Any:
        """Keep the name."""
        note(f"object {name}")
        return super().__getattribute__(name)

    def __getattr__(self, name: str) -> Any:
        """Raise an error that getattr() does not take for an absent name."""
        raise KeyError(name)

    def __eq__(self, other: object) -> bool:
        """Keep the compare."""
        note("object ==")
        return self is other

    def __hash__(self) -> int:
        """Keep the hash."""
        note("object hash")
        return 1

    def __bool__(self) -> bool:
        """Keep the truth value."""
        note("object bool")
        return True

    def __call__(self, value: float) -> float:
        """Give the value back."""
        return value


class Owned(torch.Tensor):
    """A class of tensors that keeps each name that code asks, and each function of torch that takes a tensor."""

    def __getattribute__(self, name: str) -> Any:
        """Keep the name."""
        note(f"tensor {name}")
        return super().__getattribute__(name)

    @classmethod
    def __torch_function__(cls, function: Any, kinds: Any, args: Any = (), kwargs: Any = None) -> Any:
        """Keep the function."""
        note(f"function {getattr(function, '__name__', function)}")
        return super().__torch_function__(function, kinds, args, kwargs or {})


class Noting(torch.overrides.TorchFunctionMode):
    """A mode that keeps each function of torch."""

    def __torch_function__(self, function: Any, kinds: Any, args: Any = (), kwargs: Any = None) -> Any:
        """Keep the function."""
        note(f"mode {getattr(function, '__name__', function)}")
        return function(*args, **(kwargs or {}))


HELD, OWNED, PINNED = Watched(), torch.ones(2).as_subclass(Owned), torch.ones(2).as_subclass(Owned)


def use_objects() -> float:
    """Give the object, its class and the tensor to functions of C and of Python, and read a fact with no slot."""
    kept: list[Any] = []
    kept.append(HELD)
    object.__getattribute__(HELD, "scale")
    types.MethodType(HELD, 1.0)()
    functools.partial(HELD, 1.0)()
    Watched()
    getattr(HELD, "scale")
    kept.append(OWNED)
    with torch._C.DisableTorchFunctionSubclass():
        OWNED.grad_fn, getattr(OWNED, "of_no_one", None)
        hash(nn.Parameter(torch.ones(1)))
    for tensor in (OWNED, PINNED, torch.ones(2).as_subclass(Owned)):
        tensor.shape, torch.numel(tensor)
    with Noting():
        OWNED.shape, torch.numel(PINNED), OWNED.grad_fn
    return HELD(HELD.scale)


def judge_no_code() -> list[str]:
    """Count the code of the program that runs with no trace, in a trace, and in one with a recorder of names."""
    rows, problems = [], []
    for has_recorder in (None, False, True):
        RAN.clear()
        recorder = NameRecorder(frozenset({id(HELD)}))
        trace = contextlib.nullcontext() if has_recorder is None else ForwardTrace(
            lambda: 0, module(), {id(PINNED): PINNED}, (), _DispatchLib().generation_at)
        if has_recorder:
            recorder.install()
        try:
            with trace:
                use_objects()
        finally:
            recorder.remove()
        rows.append(sorted(RAN))
        if has_recorder is not None and (trace.unheld_read is None or id(PINNED) not in trace.asked_tensors):
            problems.append(f"the trace misses a tensor: {trace.unheld_read}, {len(trace.asked_tensors)}")
    more = [[name for name in set(row) if row.count(name) > rows[0].count(name)] for row in rows[1:]]
    if more != [[], []]:
        problems.append(f"a trace runs {more[0]} of the program, and with a recorder {more[1]}")
    return problems


def functions_of(*owners: Any) -> dict[int, Any]:
    """Each function and method that some modules and classes hold, by its id."""
    kinds = (types.FunctionType, types.BuiltinFunctionType, types.MethodDescriptorType)
    return {id(value): value for owner in owners for value in vars(owner).values() if type(value) in kinds}


def call_both(values: list[int]) -> list[int]:
    """Call a function with arguments by position, and with a keyword."""
    return sorted(values) + sorted(values, reverse=True)


def find_call(code: types.CodeType, name: str) -> int:
    """The offset of the first instruction with a name in a code object."""
    return next(instruction.offset for instruction in dis.get_instructions(code) if instruction.opname == name)


def judge_quiet() -> list[str]:
    """Ask the short way about each function with each kind of first argument, and let the judges answer when it says
    that they find nothing."""
    layer, held, unheld, given = nn.Linear(2, 2), torch.ones(2), torch.ones(2), torch.ones(2)
    functional = torch.nn.functional
    functions = functions_of(builtins, list, dict, set, str, tuple, object, type, math, operator, os, time, random, weakref,
                             torch, torch._C, torch._C._nn, torch._C.TensorBase, torch.Tensor,
                             torch.Generator, torch.overrides, torch.storage._StorageBase, functional, torch.nn.init, nn.Module,
                             nn.Linear)
    # A program can give a class of its own the module of another library.
    foreign = type("Foreign", (nn.Linear,), {"__module__": "secrets"})(2, 2)
    functions |= {id(value): value for value in (
        layer, foreign, layer.forward, layer.register_buffer, held.size, held.split, held.tolist, [].append, functools.partial(len),
        torch.default_generator.get_state, torch.default_generator.initial_seed, Watched, super, HELD, nn.Parameter)}
    firsts = (sys.monitoring.MISSING, None, 1, "scale", [held], (given,), given, held, unheld, layer, nn.Linear, len,
              torch.numel, double, operator.attrgetter("scale"), functools.partial(torch.numel), object.__getattribute__,
              torch.Tensor.shape.__get__, torch.default_generator)
    fields = ("host_read", "refused_name", "attribute_names", "identity", "impure_call", "flag_read", "state_call",
              "hidden_ops", "hands_functions", "asked_tensors", "unheld_read")
    # A call with arguments by position, and one with a keyword, in code of torch and of the program.
    places = [(code, find_call(code, name)) for code in (functional.multi_head_attention_forward.__code__, call_both.__code__)
              for name in ("CALL", "CALL_KW")]
    problems, quiet = [], 0
    generation_at = _DispatchLib().generation_at

    first_new, replay_module = generation_at(torch.UntypedStorage(0)._cdata), module()

    def make_trace() -> ForwardTrace:
        """A trace of no forward that knows the held tensor and the argument."""
        trace = ForwardTrace(lambda: 0, replay_module, {id(held): held}, (given,), generation_at)
        trace._first_new = first_new
        return trace

    calls = [(function, first, code, offset) for function in functions.values() for first in firsts
             for code, offset in places]
    fast = make_trace()
    for function, first, code, offset in calls:
        if fast._is_quiet(code, offset, function, first):
            quiet += 1
            full = make_trace()
            full._judge_call(code, offset, function, first)
            wrong = [field for field in fields if bool(getattr(fast, field)) != bool(getattr(full, field))]
            wrong += ["the tensors"] * (fast.asked_tensors.keys() != full.asked_tensors.keys())
            if wrong:
                problems.append(f"{function} with {type(first).__name__} in {code.co_name}: the judges find {wrong}")
            fast = make_trace()
    print(f"  quiet: {quiet} of {len(calls)} calls take the short way", flush=True)
    if quiet < 10_000:
        problems.append(f"only {quiet} calls take the short way")
    return problems[:8]


def judge_life() -> list[str]:
    """Ask a class of the forward and dict for a function that is a new object each time, and look what the facts keep."""
    kept: list[weakref.ref[type]] = []

    def read(source: torch.Tensor) -> float:
        """Make a class that keeps its own function of C, ask it for the order of its bases, and make many dicts."""
        kept.append(weakref.ref(kind := type("Local", (), {})))
        kind.mro = kind.mro
        return float(len(kind.mro()) + len([dict.fromkeys("a") for _ in range(2000)]))

    before = len(_CALL_FACTS)
    model = Asking(read)
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        for _ in range(CALLS):
            model(torch.rand(4, WIDTH))
            ctx.flush()
    del ctx, model
    gc.collect()
    alive = sum(made() is not None for made in kept)
    problems = [f"{alive} of {len(kept)} classes of the forward live on"] if alive else []
    if len(_CALL_FACTS) - before > 200:
        problems.append(f"the facts grow from {before} to {len(_CALL_FACTS)}")
    lost = [function.__name__ for function in (torch.relu, torch.add, len, object.__new__, torch.Tensor.size)
            if _facts_of(function) is None]
    return problems + ([f"the facts do not take {lost}"] if lost else [])


def judge_kept_facts() -> list[str]:
    """Look at what the facts keep alive, and give a function of C another module."""
    problems = []
    table = [1]
    if _facts_of(table.append) is not None or _facts_of(torch.ones(1).size) is not None or _facts_of(double) is not None:
        problems.append("the facts hold a function that is bound to an object, or one of Python")
    facts = _facts_of(torch.relu)
    if facts is None or facts.function is not torch.relu or facts is not _facts_of(torch.relu):
        problems.append(f"the facts of torch.relu are {facts}")
    code, offset = torch.nn.functional.relu.__code__, 0
    trace = ForwardTrace(lambda: 0, module())
    for function in (torch.relu, len):
        before, kept = trace._is_quiet(code, offset, function, 1), function.__module__
        function.__module__ = "of_a_program"
        try:
            after = trace._is_quiet(code, offset, function, 1)
        finally:
            function.__module__ = kept
        if (before, after) != (True, False):
            problems.append(f"{function.__name__} is quiet {before}, and with another module {after}")
    return problems


def judge_namespaces() -> list[str]:
    """Sort the names of each function of torch.nn.functional and of torch.functional, and follow some names."""
    problems = []
    codes = [value.__code__ for owner in (torch.nn.functional, torch.functional, nn.Module) for value in vars(owner).values()
             if type(value) is types.FunctionType]
    for code in codes:
        names, reads = _names_of(code), reads_of(code)
        by_kind = {kind: {read.name for read in reads if read.kind is kind} for kind in ReadKind}
        if (names.attributes, names.globals, set(names.imports)) != (
                by_kind[ReadKind.ATTRIBUTE], by_kind[ReadKind.GLOBAL], by_kind[ReadKind.IMPORT]) or (
                names.is_computed, names.reads_namespace) != tuple(
                bool(by_kind[kind]) for kind in (ReadKind.COMPUTED, ReadKind.NAMESPACE)):
            problems.append(f"the names of {code.co_qualname} are {names}")
    if not any(_names_of(code).imports for code in codes):
        problems.append("no function imports a module")
    found = {id(holder): names for holder, names in _read_namespaces({"nn", "relu", "Module", "forward"}, [len, 1, torch])}
    wanted = {id(torch): {"nn", "relu"}, id(torch.nn): {"Module"}, id(nn.Module): {"forward"}}
    if any(found.get(key) != names for key, names in wanted.items()):
        problems.append(f"the walk finds {list(found.values())}")
    return problems[:8]


def double(value: float) -> float:
    """Give two times a value, on two lines."""
    result = value * 2.0
    return result


def judge_lines() -> list[str]:
    """Let code of torch call a function of the program back in two traces, and read the events of both code objects."""
    pytree = torch.utils._pytree
    problems = []
    monitoring = sys.monitoring
    of_program = monitoring.events.LINE | monitoring.events.PY_RETURN
    for _ in range(2):
        with ForwardTrace(lambda: 0, module()) as trace:
            pytree.tree_map(double, [1.0, 2.0])
            tool = next(tool for tool in (3, 4) if monitoring.get_tool(tool) is not None)
            held = [monitoring.get_local_events(tool, code) for code in (double.__code__, pytree.tree_map.__code__)]
            wrong = [code.co_qualname for code in list(trace.codes)
                     if (monitoring.get_local_events(tool, code) == of_program) == is_library_code(code)]
        lines = {(kept.code, kept.line - kept.code.co_firstlineno) for kept in trace._lines}
        if held != [of_program, 0] or wrong or not lines or {code for code, _ in lines} - trace.codes:
            problems.append(f"the events of the two code objects are {held}, the wrong ones are {wrong}, and the lines "
                            f"are {lines}")
        monitoring.use_tool_id(tool, "another tool")
        left = [monitoring.get_local_events(tool, code) for code in trace.codes]
        monitoring.free_tool_id(tool)
        if any(left):
            problems.append(f"the end of the trace leaves the events {left}")
    return problems


class Asking(nn.Module):
    """A layer times the number of a function of the source."""

    def __init__(self, read: Callable[[torch.Tensor], Any]) -> None:
        """Make the layer, and keep the function."""
        super().__init__()
        self.lin = nn.Linear(WIDTH, WIDTH)
        self.read = read

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Run the layer."""
        return self.lin(source) * float(self.read(source))


def outcome_of(model: nn.Module, *sizes: tuple[int, ...]) -> tuple[int, str, dict[str, int]]:
    """The count of the replays of a model, its refusal, and the other reasons of its eager calls."""
    torch.manual_seed(1)
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        for _ in range(CALLS):
            model(*(torch.rand(size) for size in sizes))
            ctx.flush()
        return ctx.replay_outcomes[ReplayOutcome.DONE], str(ctx.replay_refusal), dict(ctx.replay_refusals)


def refusal_of(model: nn.Module, *sizes: tuple[int, ...]) -> tuple[int, str]:
    """The count of the replays of a model, and its refusal."""
    return outcome_of(model, *sizes)[:2]


def judge_modules() -> list[str]:
    """Look for the module of functions of many kinds, which tells if a watch sees their state."""
    clock = functools.lru_cache(time.monotonic)
    modules = {"math": math.sin, "random": random.randint, "torch": torch.relu, "torch._C._nn": torch._C._nn.linear,
               "builtins": [].append, "functools": functools.partial(len), "time": clock, __name__: HELD,
               "torch.nn.modules.activation": nn.ReLU()}
    return [f"{function!r} has the module {_module_of(function)!r}, not {name!r}" for name, function in modules.items()
            if _module_of(function) != name]


class Keeping(nn.Module):
    """A forward that keeps its states in a list, through the bound function of the list."""

    def __init__(self, states: list[Any]) -> None:
        """Make the layer, and keep the list of the weak references."""
        super().__init__()
        self.lin = nn.Linear(WIDTH, WIDTH)
        self.keep_weakly = lambda state: states.append(weakref.ref(state))

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Run the layer."""
        kept: list[tuple[int, torch.Tensor]] = []
        keep = kept.append
        keep((0, self.lin(source)))
        self.keep_weakly(kept[0][1])
        return kept[0][1] + 1.0


def judge_kept() -> list[str]:
    """Look for the states of a forward after its session."""
    states: list[Any] = []
    refusal_of(Keeping(states), (4, WIDTH))
    gc.collect()
    alive = sum(state() is not None for state in states)
    return [] if states and alive == 0 else [f"{alive} of {len(states)} states live after the session"]


def judge_pace() -> list[str]:
    """Count the traces of a forward that makes a class in each call, with two sizes in turn."""
    model, traces = Asking(lambda _source: len(type("Late", (torch.Tensor,), {}).__name__)), [0]
    plain = ForwardTrace.__enter__

    def enter(trace: ForwardTrace) -> ForwardTrace:
        """Count the trace, and start it."""
        traces[0] += 1
        return plain(trace)

    with patched(ForwardTrace, "__enter__", enter), CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        for call in range(400):
            model(torch.rand(4 + 2 * (call % 2), WIDTH))
            if call < CALLS:
                ctx.flush()
    return [] if 0 < traces[0] < 40 else [f"{traces[0]} of 400 calls run under a trace"]


def judge_fork() -> list[str]:
    """Fork in a trace of the pins, in its own thread and in another one."""
    before = warm_classes()
    codes = []

    def fork_and_look() -> None:
        """Fork, and end the child with 0 when its classes are as before."""
        child = os.fork()
        if child == 0:
            is_right = [fields_of(cls) for cls in CLASSES] == before and torch.ones(1)._version == 0
            os._exit(0 if is_right else 1)
        codes.append(os.waitstatus_to_exitcode(os.waitpid(child, 0)[1]))

    with ForwardTrace(lambda: 0, module()) as trace:
        fork_and_look()
        thread = threading.Thread(target=fork_and_look)
        thread.start()
        thread.join()
        torch.ones(1)._version
    problems = [] if codes == [0, 0] else [f"the children end with {codes}"]
    if trace.missed_names or trace.refused_name is None or [fields_of(cls) for cls in CLASSES] != before:
        problems.append("the trace of the parent does not go on after the fork")
    return problems


class Reader(torch.Tensor):
    """A subclass whose method reads a fact of the class that it derives from."""

    def read_version(self) -> int:
        """The count of the writes."""
        return super()._version


READ_VERSION = torch.Tensor._version.__get__
HELD_READ = functools.partial(READ_VERSION)
READ_ANY = object.__getattribute__
HELD_READ_ANY = functools.partial(READ_ANY)
CALL_READ = READ_VERSION.__call__
HOLDER = types.SimpleNamespace(read=READ_ANY)


class Static:
    """A class that holds a reader as a static method."""

    read = staticmethod(READ_ANY)


# A subclass of super.  With the name super at the top of a module, CPython has no LOAD_SUPER_ATTR in it.
Parent = type("Parent", (builtins.super,), {})


def read_by_default(tensor: torch.Tensor, read: Callable[..., Any] = READ_ANY) -> int:
    """Give a default of this function to a function of C."""
    return accumulated(tensor, read)


def accumulated(tensor: torch.Tensor, read: Callable[..., Any]) -> int:
    """Let a function of C call a reader that is not its first argument."""
    return list(itertools.accumulate([tensor, "_version"], read))[1]


def grouped(tensor: torch.Tensor, read: Callable[..., Any]) -> int:
    """The same for a function of one argument."""
    return next(iter(itertools.groupby([tensor], read)))[0]


def read_by_variable(tensor: torch.Tensor) -> int:
    """Read an attribute of a super object that a variable holds."""
    parent = super(torch.Tensor, tensor)
    return parent._version


# Each form of a read that asks no slot of the class, with the name that the refusal must hold.
DIRECT_READS: dict[str, tuple[str, Callable[[torch.Tensor], Any]]] = {
    "descriptor": ("_version", lambda tensor: torch.Tensor._version.__get__(tensor)),
    "descriptor of the class of the tensor": ("_version", lambda tensor: type(tensor)._version.__get__(tensor)),
    "descriptor of the vars": ("_version", lambda tensor: vars(torch._C.TensorBase)["_version"].__get__(tensor)),
    "descriptor of the base": ("_base", lambda tensor: torch.Tensor._base.__get__(tensor) is None),
    "descriptor of the gradient": ("grad", lambda tensor: torch._C.TensorBase.grad.__get__(tensor) is None),
    "descriptor of the address": ("_cdata", lambda tensor: torch._C.TensorBase._cdata.__get__(tensor) % 7),
    "descriptor in a comprehension": ("_version", lambda tensor: sum([torch.Tensor._version.__get__(one)
                                                                      for one in (tensor,)])),
    "type of the descriptor": ("_version", lambda tensor: types.GetSetDescriptorType.__get__(
        torch.Tensor._version, tensor)),
    "global": ("_version", lambda tensor: READ_VERSION(tensor)),
    "partial": ("_version", lambda tensor: HELD_READ(tensor)),
    "map": ("_version", lambda tensor: next(map(torch.Tensor._version.__get__, [tensor]))),
    "map of a global": ("_version", lambda tensor: next(map(READ_VERSION, [tensor]))),
    "key": ("code of C", lambda tensor: len([min([tensor], key=torch.Tensor._version.__get__)])),
    "key of a global": ("READ_VERSION", lambda tensor: len([min([tensor], key=READ_VERSION)])),
    "super": ("_version", lambda tensor: super(torch.Tensor, tensor)._version),
    "super of the gradient": ("grad", lambda tensor: super(torch.Tensor, tensor).grad is None),
    "super in a method": ("_version", lambda tensor: tensor.as_subclass(Reader).read_version()),
    "super in a variable": ("super", read_by_variable),
    "map of super": ("super", lambda tensor: next(map(super, [torch.Tensor], [tensor]))._version),
    "map of __getattribute__": ("__getattribute__", lambda tensor: next(map(object.__getattribute__, [tensor],
                                                                            ["_version"]))),
    "map of a held __getattribute__": ("__getattribute__", lambda tensor: next(map(READ_ANY, [tensor], ["_version"]))),
    "partial of __getattribute__": ("__getattribute__", lambda tensor: functools.partial(
        object.__getattribute__, tensor)("_version")),
}
DIRECT_READS |= {
    "getattr of __get__": ("_version", lambda tensor: getattr(torch.Tensor._version, "__get__")(tensor)),
    "getattr of __get__ as a key": ("code of C", lambda tensor: next(iter(itertools.groupby(
        [tensor], getattr(torch.Tensor._version, "__get__"))))[0]),
    "attrgetter of __get__ as a key": ("code of C", lambda tensor: next(iter(itertools.groupby(
        [tensor], operator.attrgetter("__get__")(torch.Tensor._version))))[0]),
    "methodcaller of __get__": ("__get__", lambda tensor: operator.methodcaller("__get__", tensor)(
        torch.Tensor._version)),
    "methodcaller of __get__ in a map": ("__get__", lambda tensor: next(map(
        operator.methodcaller("__get__", tensor), [torch.Tensor._version]))),
    "subclass of super": ("super", lambda tensor: Parent(torch.Tensor, tensor)._version),
    "__call__ of __get__": ("_version", lambda tensor: CALL_READ(tensor)),
    "accumulate of a global": ("code of C", lambda tensor: accumulated(tensor, READ_ANY)),
    "accumulate of a partial": ("code of C", lambda tensor: accumulated(tensor, HELD_READ_ANY)),
    "accumulate of a namespace": ("code of C", lambda tensor: accumulated(tensor, HOLDER.read)),
    "accumulate of a static method": ("code of C", lambda tensor: accumulated(tensor, Static.read)),
    "accumulate of a default": ("code of C", read_by_default),
    "accumulate of an attribute": ("code of C", lambda tensor: accumulated(tensor, object.__getattribute__)),
    "groupby of a global": ("READ_VERSION", lambda tensor: grouped(tensor, READ_VERSION)),
}


class Settings:
    """A configuration whose values a dict holds, read with object.__getattribute__ in a local name."""

    def __init__(self, **values: float) -> None:
        """Keep the values."""
        object.__setattr__(self, "_values", values)

    def __getattr__(self, name: str) -> float:
        """Read a value.  An absent name gives a KeyError."""
        read = object.__getattribute__
        return read(self, "_values")[name]


SETTINGS = Settings(scale=2.0)
KNOWN_READS: dict[str, Callable[[torch.Tensor], Any]] = {
    "configuration with a reader": lambda _tensor: SETTINGS.scale,
    "accumulate of a sum": lambda tensor: list(itertools.accumulate(tensor.shape, operator.add))[-1],
    "sort with a key": lambda tensor: sorted(tensor.shape, key=lambda size: -size)[0],
    "descriptor": lambda tensor: torch.Tensor.ndim.__get__(tensor),
    "map": lambda tensor: sum(map(operator.attrgetter("ndim"), [tensor])),
    "super": lambda tensor: super(torch.Tensor, tensor).ndim,
    "name of the metaclass": lambda tensor: len(getattr(tensor, "__name__", "none")),
}


def judge_direct() -> list[str]:
    """Read a fact and a known name with no slot."""
    problems = []
    for name, (wanted, read) in DIRECT_READS.items():
        replays, refusal = refusal_of(Asking(read), (4, WIDTH))
        if replays != 0 or wanted not in refusal:
            problems.append(f"{name}: {replays} calls replay, and the refusal is {refusal!r}")
    for name, read in KNOWN_READS.items():
        replays, refusal = refusal_of(Asking(read), (4, WIDTH))
        if replays == 0 or refusal != "None":
            problems.append(f"known name, {name}: {replays} calls replay, and the refusal is {refusal!r}")
    return problems


def judge_try_again() -> list[str]:
    """Let the first traces of a model miss a name, as a class of another thread does."""
    misses = [3]
    plain = ReplayPins.refusal_of

    def judge(pins: ReplayPins, trace: ForwardTrace, *args: Any) -> Any:
        """Give the first traces a miss, after their end."""
        misses[0] -= 1
        trace.missed_names |= misses[0] >= 0
        return plain(pins, trace, *args)

    with patched(ReplayPins, "refusal_of", judge):
        replays, refusal, reasons = outcome_of(nn.Linear(WIDTH, WIDTH), (4, WIDTH))
    is_right = replays > 0 and refusal == "None" and reasons.get("missed names") == 3
    problems = [] if is_right else [
        f"{replays} calls replay, the refusal is {refusal!r}, and the reasons are {reasons}"]
    with ForwardTrace(lambda: 0, module()) as trace:
        made: list[type] = []
        thread = threading.Thread(target=lambda: made.append(type("Foreign", (torch.Tensor,), {})))
        thread.start()
        thread.join()
    return problems if trace.missed_names else [*problems, "a class of another thread is no miss"]


class Computed(nn.Module):
    """A forward that computes the names of its layers, with a list whose name only a method of a tensor has."""

    def __init__(self) -> None:
        """Make the layers and the list."""
        super().__init__()
        self.layer0, self.layer1, self.layer2 = nn.Linear(WIDTH, WIDTH), nn.Flatten(), nn.ReLU()
        self.flatten = [1, 2]

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Run each layer."""
        for index in range(3):
            source = getattr(self, f"layer{index}")(source)
        return source * 2.0


class Graded(nn.Module):
    """A forward that sets the modes of PyTorch for a part of its ops, which calls functions of C with no tensor."""

    def __init__(self) -> None:
        """Make the layer."""
        super().__init__()
        self.lin = nn.Linear(WIDTH, WIDTH)

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Run the layer with grad mode on, and the rest with grad mode off."""
        with torch.enable_grad():
            state = self.lin(source)
        with torch.no_grad():
            return state.detach() * 2.0


def judge_recorder() -> list[str]:
    """Replay a forward whose object has an attribute that only the trace asks a class for."""
    replays, refusal = refusal_of(Computed(), (4, WIDTH))
    return [] if replays > 0 and refusal == "None" else [f"{replays} calls replay, and the refusal is {refusal!r}"]


def judge_unseen() -> list[str]:
    """Write the __getattribute__ of the class in a forward."""
    plain = torch._C.TensorBase.__getattribute__

    def take_out(_source: torch.Tensor) -> float:
        """Give the class another __getattribute__, and take it away again."""
        torch.Tensor.__getattribute__ = lambda tensor, name: plain(tensor, name)
        del torch.Tensor.__getattribute__
        return 2.0

    def make_class(source: torch.Tensor) -> float:
        """Read a fact of a tensor of a class that the forward makes."""

        class Late(torch.Tensor):
            """A class of the forward."""

        late = source.detach().as_subclass(Late)
        # Else the class calls __torch_function__ for the read, which gives an event.
        with torch._C.DisableTorchFunctionSubclass():
            return late._version + 2.0

    def drop_class(source: torch.Tensor) -> float:
        """The same, and make garbage, so Python frees the class before the end of the forward."""
        number = make_class(source)
        kept = [[place] for place in range(200)]
        return number + 0.0 * len(kept)

    before = warm_classes()[0][0]
    problems = []
    for read, threshold in ((take_out, 0), (make_class, 0), (drop_class, 5)):
        kept = gc.get_threshold()
        gc.set_threshold(threshold)
        try:
            replays, _, reasons = outcome_of(Asking(read), (4, WIDTH))
        finally:
            gc.set_threshold(*kept)
        if replays != 0 or "missed names" not in reasons:
            problems.append(f"{read.__name__}: {replays} calls replay, and the reasons are {reasons}")
    if fields_of(torch.Tensor)[0] != before:
        problems.append("the class keeps another slot")
    return problems


def judge_new_name() -> list[str]:
    """Ask for a name that the class of a tensor has and that no table holds, as one of a new PyTorch."""
    torch.Tensor.fact_of_a_new_version = property(lambda _self: 2.0)
    try:
        replays, refusal = refusal_of(Asking(lambda source: source.fact_of_a_new_version), (4, WIDTH))
    finally:
        del torch.Tensor.fact_of_a_new_version
    is_right = replays == 0 and "fact_of_a_new_version" in refusal and "test_tensor_names.py:" in refusal
    problems = [] if is_right else [f"{replays} calls replay, and the refusal is {refusal!r}"]
    anchor, guards = torch.ones(4), torch._C._dynamo.guards
    functions: dict[str, Callable[[torch.Tensor], Any]] = {
        "compute_overlapping_tensors": lambda source: len(guards.compute_overlapping_tensors([source, anchor], False)),
        "compute_overlapping_tensors by keywords": lambda source: len(
            guards.compute_overlapping_tensors(**{"tensors": [source, anchor], "symbolic": False})),
        "_increment_version with no signature": lambda source: torch._C._increment_version([source]) is None,
    }
    for name, read in functions.items():
        replays, refusal = refusal_of(Asking(read), (4, WIDTH))
        if replays != 0 or name.partition(" ")[0] not in refusal:
            problems.append(f"{name}: {replays} calls replay, and the refusal is {refusal!r}")
    return problems


def judge_fallback() -> list[str]:
    """Trace with a module that has no reader, and look for the rule by the names in the code."""
    plain = module()
    kept = plain.reads_names
    plain.reads_names = False
    try:
        rows = [refusal_of(Asking(lambda source: source._version + 2), (4, WIDTH)),
                refusal_of(Asking(lambda source: source.shape[0]), (4, WIDTH))]
    finally:
        plain.reads_names = kept
    is_right = rows[0][0] == 0 and "_version" in rows[0][1] and rows[1][0] > 0
    return [] if is_right else [f"the forwards give {rows}"]


class Attention(nn.Module):
    """A transformer block in the usual form: norms, heads, a causal mask and a feed-forward part."""

    def __init__(self, heads: int = 2) -> None:
        """Make the layers."""
        super().__init__()
        self.heads = heads
        self.first, self.second = nn.LayerNorm(WIDTH), nn.LayerNorm(WIDTH)
        self.queries, self.out = nn.Linear(WIDTH, 3 * WIDTH), nn.Linear(WIDTH, WIDTH)
        self.up, self.down = nn.Linear(WIDTH, 4 * WIDTH), nn.Linear(4 * WIDTH, WIDTH)
        self.register_buffer("mask", torch.tril(torch.ones(64, 64, dtype=torch.bool)))

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Run attention and the feed-forward part."""
        batch, length, width = source.shape
        query, key, value = self.queries(self.first(source)).chunk(3, dim=-1)
        query, key, value = (part.view(batch, length, self.heads, width // self.heads).transpose(1, 2)
                             for part in (query, key, value))
        weights = (query @ key.transpose(-2, -1)) * key.size(-1) ** -0.5
        weights = weights.masked_fill(~self.mask[:length, :length], float("-inf")).softmax(dim=-1)
        mixed = (weights @ value).transpose(1, 2).contiguous().view(batch, length, width)
        state = source + self.out(mixed)
        return state + self.down(nn.functional.gelu(self.up(self.second(state))))


class Residual(nn.Module):
    """A block of a residual network: two convolutions with their norms, and a projection of the input."""

    def __init__(self) -> None:
        """Make the layers."""
        super().__init__()
        self.first, self.second = nn.Conv2d(3, WIDTH, 3, padding=1), nn.Conv2d(WIDTH, WIDTH, 3, padding=1)
        self.first_norm, self.second_norm = nn.BatchNorm2d(WIDTH), nn.BatchNorm2d(WIDTH)
        self.project = nn.Conv2d(3, WIDTH, 1)

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Run the block, and pool the result."""
        state = torch.relu(self.first_norm(self.first(source)))
        state = self.second_norm(self.second(state))
        if state.shape != source.shape:
            source = self.project(source)
        return nn.functional.adaptive_avg_pool2d(torch.relu(state + source), 1).flatten(1)


class Recurrent(nn.Module):
    """A loop of an LSTM cell in plain operations over the steps of a sequence."""

    def __init__(self) -> None:
        """Make the gates."""
        super().__init__()
        self.gates = nn.Linear(2 * WIDTH, 4 * WIDTH)

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Run each step, and return the last state."""
        state = source.new_zeros(source.size(0), WIDTH)
        cell = torch.zeros_like(state)
        for step in range(source.size(1)):
            take, forget, give, value = self.gates(torch.cat([source[:, step], state], dim=1)).chunk(4, 1)
            cell = cell * forget.sigmoid() + take.sigmoid() * value.tanh()
            state = give.sigmoid() * cell.tanh()
        return state


def judge_usual() -> list[str]:
    """Replay the usual blocks."""
    problems = []
    for model, size in ((Attention(), (2, 5, WIDTH)), (Residual(), (2, 3, 6, 6)), (Recurrent(), (2, 4, WIDTH)),
                        (Graded(), (4, WIDTH))):
        replays, refusal = refusal_of(model.eval(), size)
        if replays == 0 or refusal != "None":
            problems.append(f"{type(model).__name__}: {replays} calls replay, and the refusal is {refusal!r}")
    return problems


CASES: dict[str, Callable[[], list[str]]] = {
    "stopped": judge_stopped,
    "interrupted": judge_interrupted,
    "no code": judge_no_code,
    "lines": judge_lines,
    "quiet": judge_quiet,
    "namespaces": judge_namespaces,
    "kept facts": judge_kept_facts,
    "life": judge_life,
    "modules": judge_modules,
    "kept": judge_kept,
    "pace": judge_pace,
    "direct": judge_direct,
    "fork": judge_fork,
    "unseen": judge_unseen,
    "try again": judge_try_again,
    "new name": judge_new_name,
    "recorder": judge_recorder,
    "fallback": judge_fallback,
    "usual": judge_usual,
}


def main(names: list[str]) -> int:
    """Run the named cases, or each case (run_cases)."""
    torch.set_num_threads(1)
    return run_cases("test_tensor_names", CASES, names)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

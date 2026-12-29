#!/usr/bin/env python3
"""The functions of C that a traced forward can call do what the table of calls_of_c.py says.

A function of C gives no event for a name that it asks of an object, and none for
a function that it calls.  The table calls a function quiet when it asks for
special names alone and calls nothing that it gets.  This test gives objects that
keep each question, and a function that keeps each call, to every quiet function.

    versions     the entries hold for this CPython and this PyTorch
    functions    the quiet functions of the modules
    classes      the constructors and the methods of the classes of C
    handed       no quiet function calls a function that it gets
    loud         a function that reads a name or calls another one is not quiet, and
                 one that the table does not hold has no kind
    calls        the kind of a call finds the function behind a method, a super object,
                 a class of the program and an object that a program can call

Usage:
    python test_calls_of_c.py [CASE ...]

Exit 0 when each case passes, 1 otherwise.
"""

from __future__ import annotations

import collections
import functools
import itertools
import json
import operator
import platform
import sys
import threading
import types
from collections.abc import Callable, Iterator
from pathlib import Path
from typing import Any

import numpy
import torch

sys.path.insert(0, str(Path(__file__).resolve().parent))

import calls_of_c
from calls_of_c import GROUPS, READ_FOR, CallKind, kind_of
from case_runner import run_cases
from replay_pins import _kind_of_call, _unwrap_call

QUIET = (CallKind.QUIET, CallKind.SHOWS)
# Each name with no two underscores at both ends that something asked of a spy, with the first place.
ASKED: dict[str, str] = {}
# Each place that called a function which it got.
CALLED: list[str] = []
# The place that asks.
NOW = [""]
ITEMS = (("first", 1), ("second", 2))
# The functions that wait, write a text or change a state of the interpreter, and __build_class__, which runs the body
# of a class: code of Python, which gives events.
SKIPPED = {"print", "acquire", "release", "_abc_register", "warn", "warn_explicit", "__exit__", "__build_class__"}
# The names that a text of a class over OrderedDict asks for.  The walk holds each method of the class.
OF_A_TEXT = frozenset({"items", "keys"})


def make_spy(base: type, body: dict[str, Any], *args: Any) -> Any:
    """An object of a class that derives from base, has the methods of body and keeps each name that code asks of it."""

    def keep_name(self: Any, name: str) -> Any:
        """Keep a name, and give the attribute."""
        if not (name.startswith("__") and name.endswith("__")):
            ASKED.setdefault(name, NOW[0])
        return base.__getattribute__(self, name)

    return type(f"Spy{base.__name__}", (base,), {**body, "__getattribute__": keep_name})(*args)


def start_steps(self: Any) -> Any:
    """Start the steps of an iterator again, and give the iterator."""
    vars(self)["step"] = 0
    return self


def take_step(self: Any) -> int:
    """Give 1 three times, and then end."""
    vars(self)["step"] = vars(self).get("step", 0) + 1
    if vars(self)["step"] > 3:
        raise StopIteration
    return 1


def make_spies() -> list[Any]:
    """One spy of each kind: a plain object, a number, a list, two mappings, an iterator that is also a context, and one
    of each class of C that a program derives from."""
    one, itself = (lambda self, *_: 1), (lambda self, *_: self)
    number = dict.fromkeys(("__index__", "__float__", "__len__", "__hash__", "__bool__", "__abs__", "__round__",
                            "__trunc__", "__floor__", "__ceil__", "__neg__", "__pos__", "__invert__"), one)
    listing = {"__len__": lambda self: 2, "__getitem__": lambda self, place: ITEMS[place],
               "__iter__": lambda self: iter(ITEMS)}
    mapping = {"keys": lambda self: ["first"], "__getitem__": one, "__iter__": lambda self: iter(["first"]),
               "__len__": one}
    steps = {"__iter__": start_steps, "__next__": take_step, "__await__": start_steps,
             **dict.fromkeys(("__aiter__", "__anext__"), itself), **dict.fromkeys(("__enter__", "__exit__"), one)}
    return [make_spy(object, {}), make_spy(object, number), make_spy(object, listing), make_spy(object, mapping),
            make_spy(object, {"items": lambda self: ITEMS}), make_spy(object, steps), make_spy(dict, {}, ITEMS),
            make_spy(collections.OrderedDict, {}, ITEMS), make_spy(collections.deque, {}, ITEMS), make_spy(list, {}, ITEMS),
            make_spy(tuple, {}, ITEMS), make_spy(set, {}, ITEMS), make_spy(str, {}, "text"), make_spy(int, {}, 1),
            make_spy(float, {}, 1.0), make_spy(type, {}, "Made", (), {})]


def ask(place: str, call: Callable[..., Any], *args: Any) -> None:
    """Make one call, take some items of an iterator that it gives, and ignore each error."""
    NOW[0] = place
    try:
        result = call(*args)
        if hasattr(type(result), "__next__"):
            collections.deque(itertools.islice(result, 3), maxlen=0)
    except (Exception, StopAsyncIteration, GeneratorExit):
        return


def ask_beside(name: str, function: Callable[..., Any], spies: list[Any]) -> None:
    """Give each spy to a function alone, and before and after a number, a text and a list, which each call gets anew."""
    for make_args in (tuple, lambda: (1,), lambda: ("first",), lambda: ([*ITEMS],)):
        for spy in spies:
            ask(f"{name}(spy, *{make_args()})", function, spy, *make_args())
            ask(f"{name}(*{make_args()}, spy)", function, *make_args(), spy)


def quiet_functions(is_class: bool) -> Iterator[tuple[str, Any, Any]]:
    """The name, the function and the owner of each quiet entry whose owner is a class, or whose owner is a module."""
    for group in GROUPS:
        for name in group.names.split():
            if isinstance(group.owner, type) is is_class and group.kind in QUIET and name not in SKIPPED:
                yield f"{group.owner.__name__}.{name}", vars(group.owner)[name], group.owner


def names_outside(allowed: frozenset[str]) -> list[str]:
    """The problem that a spy got a question for a name which the trace does not count, or none."""
    unknown = {name: place for name, place in ASKED.items() if name not in allowed}
    return [f"the quiet functions ask for the names {unknown}"] if unknown else []


def judge_versions() -> list[str]:
    """Compare the versions that the table names with the ones that run.  For other ones, read each entry again."""
    running = (".".join(platform.python_version_tuple()[:2]), ".".join(torch.__version__.split(".")[:2]))
    return [] if running == READ_FOR else [f"the table holds for {READ_FOR}, and these are {running}"]


def judge_functions() -> list[str]:
    """Give each spy to each quiet function of a module, at each place of up to two arguments."""
    # A class of abc keeps its own data under this name, and the cache token tells its changes.
    problems, of_abc = [], frozenset({"_abc_impl"})
    for name, function, _ in quiet_functions(False):
        ASKED.clear()
        ask_beside(name, function, make_spies())
        allowed = calls_of_c.names_asked(function) | (OF_A_TEXT if kind_of(function) is CallKind.SHOWS else frozenset())
        problems += names_outside(of_abc | allowed)
        if function is dict and "keys" not in ASKED:
            problems.append("dict() asks no mapping for its keys, so the spies hear nothing")
    return problems


def judge_classes() -> list[str]:
    """Give each spy to each quiet method of a class, with an object of that class."""
    samples: dict[type, Callable[[], Any]] = {
        str: lambda: "text", bytes: lambda: b"text", int: lambda: 3, float: lambda: 1.5, range: lambda: range(3),
        slice: lambda: slice(1, 2), dict: lambda: dict(ITEMS), list: lambda: [*ITEMS], tuple: lambda: ITEMS,
        set: lambda: {*ITEMS}, frozenset: lambda: frozenset(ITEMS), collections.deque: lambda: collections.deque(ITEMS),
        collections.OrderedDict: lambda: collections.OrderedDict(ITEMS), property: lambda: property(len),
        types.MappingProxyType: lambda: types.MappingProxyType(dict(ITEMS)), object: object}
    problems = []
    for name, method, owner in quiet_functions(True):
        ASKED.clear()
        for spy in make_spies():
            targets = [samples[owner]] if owner in samples else []
            targets += [lambda spy=spy: spy] if isinstance(spy, owner) else []
            for make_target in targets:
                ask(f"{name}(spy)", method, make_target(), spy)
                ask(f"{name}('first', spy)", method, make_target(), "first", spy)
        problems += names_outside(calls_of_c.names_asked(method) | (
            OF_A_TEXT if kind_of(method) is CallKind.SHOWS else frozenset()))
    return problems


def judge_handed() -> list[str]:
    """Give a function that keeps its calls to each quiet function, and look that nobody calls it."""

    def keep_call(*_args: Any, **_options: Any) -> int:
        """Keep the place that calls."""
        CALLED.append(NOW[0])
        return 1

    for name, function, _ in (*quiet_functions(False), *quiet_functions(True)):
        ask_beside(name, function, [keep_call])
    # An own __new__ or an own metaclass is code of Python, which gives events.
    problems = [f"these quiet functions call what they get: {sorted(set(CALLED))}"] if CALLED else []
    ask("map(function)", map, keep_call, [1])
    return problems + ([] if CALLED else ["the function does not keep its calls"])


def judge_loud() -> list[str]:
    """Look at the functions that read a name or call another function, and at some that the table does not hold."""
    loud = {vars: CallKind.WHOLE, dir: CallKind.WHOLE, map: CallKind.FIRST, filter: CallKind.FIRST, iter: CallKind.ONE,
            functools.reduce: CallKind.FIRST, itertools.groupby: CallKind.LATER, itertools.accumulate: CallKind.LATER,
            sorted: CallKind.KEYED, operator.call: CallKind.FIRST, vars(str)["format"]: CallKind.TEMPLATE,
            vars(object)["__getattribute__"]: CallKind.WHOLE, vars(object)["__reduce_ex__"]: CallKind.WHOLE,
            vars(list)["sort"]: CallKind.KEYED, collections.defaultdict: CallKind.FIRST}
    problems = [f"{function} has the kind {kind_of(function)}" for function, kind in loud.items() if kind_of(function) is not kind]
    # A function of numpy that reads a file or a clock, and one that calls a function of the program.
    problems += [f"{function} passes" for function in (numpy.load, numpy.loadtxt, numpy.fromfile, numpy.datetime64,
                                                       numpy.array2string, numpy.frompyfunc(abs, 1, 1), numpy.ndarray.tofile)
                 if _kind_of_call(function) is not None]
    unknown = (eval, exec, compile, __import__, sys.setrecursionlimit, vars(type)["__subclasses__"], threading.local,
               json.decoder.scanstring, torch._C._get_privateuse1_backend_name, torch.get_num_threads)
    return problems + [f"{function} has the kind {_kind_of_call(function)}" for function in unknown
                       if _kind_of_call(function) is not None]


def judge_calls() -> list[str]:
    """Look for the function behind each kind of object that code can call."""

    class Kind(dict):
        """A class of the program with an own method in the place of one of C."""

        def __reduce_ex__(self, protocol: int) -> Any:
            """Call the method of C."""
            return super().__reduce_ex__(protocol)

        def find_method(self) -> Any:
            """The method of C behind the one of this class."""
            return super().__reduce_ex__

    class Called:
        """A class whose objects a program can call."""

        def __call__(self) -> int:
            """Give a number."""
            return 1

    kind, wrong = Kind(), []
    for name, function, expected in (
            ("a method of a list", [].append, CallKind.QUIET), ("a class method", dict.fromkeys, CallKind.QUIET),
            ("the reader of an object", kind.__getattribute__, CallKind.WHOLE), ("super()", kind.find_method(), CallKind.WHOLE),
            ("the format of a text", "{0.scale}".format, CallKind.TEMPLATE), ("a class of the program", Kind, CallKind.QUIET),
            ("an object with a __call__", Called(), CallKind.QUIET), ("a function", ask, CallKind.QUIET),
            ("an itemgetter", operator.itemgetter(1), CallKind.QUIET), ("an attrgetter", operator.attrgetter("a"), CallKind.GETTER),
            ("a partial", functools.partial(vars, kind), CallKind.WHOLE), ("a memo", functools.lru_cache(ask), CallKind.QUIET),
            ("a function of numpy", numpy.sqrt, CallKind.PLAIN), ("a known function of torch", torch.relu, CallKind.QUIET),
            ("a field of a class", vars(Called)["__dict__"].__get__, CallKind.FIELD),
            ("a class over a map", type("Mapped", (map,), {}), None), ("a class of numpy of a file", numpy.memmap, None),
            ("a class over such a class", type("Table", (numpy.memmap,), {}), None),
            ("a class of an archive", numpy.lib.npyio.NpzFile, None)):
        found = _kind_of_call(_unwrap_call(function, None)[0])
        if found is not expected:
            wrong.append(f"{name} has the kind {found}")
    return wrong


CASES: dict[str, Callable[[], list[str]]] = {
    "versions": judge_versions,
    "functions": judge_functions,
    "classes": judge_classes,
    "handed": judge_handed,
    "loud": judge_loud,
    "calls": judge_calls,
}


def main(names: list[str]) -> int:
    """Run the named cases, or each case (run_cases)."""
    return run_cases("test_calls_of_c", CASES, names)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

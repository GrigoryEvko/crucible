#!/usr/bin/env python3
"""A write of a name that a forward can read ends the plan, on each way that a forward can read one.

A plan holds what the walk of the pins found and what the traced forward read
(replay_pins.py).  A write that the forward does read and that no watch sees would
give wrong tensors with no error.

Each case multiplies the result of a model by a number.  The plan answers calls,
the program makes one write, and each later call must give the result of the
forward itself.  The code of the change is no code of the forward, so it does not
tell the name.

    name of ...     the forward reads the number by a name in its code, by a text that
                    is no identifier, or by a name that it computes, also of an
                    object that it makes and of super()
    whole ...       the forward reads each name of an object, as vars() and copy do
    list ...        the write changes a list in place, which no watcher sees, and the forward
                    reads the list by its name or on a way that holds no name of it
    order ...       the program moves a key of an OrderedDict, which no watcher sees
    library ...     the write reaches a dict, a list or an object that a module or a class
                    of a library holds, which the forward or a function of the library reads
    set ...         the write changes a set in place, which no watcher sees
    slot ..., field ...
                    the write changes a slot of an object or of a field of a dataclass, which no
                    watcher sees
    proxy ...       the forward reads a dict through a proxy
    special ...     the interpreter or code of C looks a name up with no name in any
                    code: an operator, a pattern, a conversion, "yield from"
    function ...    a function of C reads a name, or calls another one that does
    key ...         a function of C calls the key that the code names or makes
    stored ...      the program keeps a method of C of an object, or a reader of names
    unknown ...     code of C calls a function of C that no table holds, so no plan comes
    accessor, factory
                    code of C calls a function of the program that no code names
    class ...       the write is one of a class, of a base or of a metaclass, or it
                    changes the class, the flags of it or the __dict__ of an object
    logger ...      the program keeps a value on a logger
    alias ...       the program keeps a view of a buffer or of a weight beside it, and gives the view other bytes
    data ...        the forward makes a tensor from data of Python, which the write changes
    context ...     the forward sets a ContextVar and reads it, or reads one of the program
    import ...      the forward has an import of a module that is not loaded
    dict ...        the write reaches the number by another change of a dict
    model ...       the model itself holds the number
    silent ...      a change with no event: a register() of abc, a new name of a class or
                    of a function, and the end of the entries of a memo
    memo ...        the program fills a memo with a bound that the forward calls

Usage:
    python test_late_writes.py [CASE ... | --part K/N]

Exit 0 when each case passes, 1 otherwise.
"""

from __future__ import annotations

import ast
import ctypes
import functools
import gc
import itertools
import logging
import os
import signal
import statistics
import sys
import tempfile
import threading
import types
from pathlib import Path
from typing import Any, NamedTuple

import torch

sys.path.insert(0, str(Path(__file__).resolve().parent))

import replay_pins
from case_runner import run_cases
from crucible_native import CrucibleNative, ReplayFollow, ReplayOutcome, _DispatchLib
from replay_pins import _DICT_FIELD, _MOST_ITEMS, ForwardTrace, NameRecorder, ReplayPins, _lists_in, _PinWalk

WIDTH = 8
# The name of the module of the program of a case.
MODULE = "late_writes_of_the_program"
# The calls up to a plan that answers some, and the calls after the write.
CALLS_BEFORE, CALLS_AFTER = 24, 12
# The reasons of a try that gives no plan, because the next walk must read more (EAGER_REASONS).
OTHER_WALKS = frozenset({"recorder", "getattr", "unknown code", "state of a library", "missed names"})

# The objects of the chain and the weights of judge_counts, and the looks that each object can cost.
CHAIN, MOST_LOOKS = 300, 20

# What each case can use.  LATE is the name of the number, which no code of a forward gets from here.
PRELUDE = '''
import abc, argparse, collections, collections.abc, copy, dataclasses, enum, functools, heapq, inspect, itertools
import operator, pickle, string, types, typing, weakref
import numpy as np
import torch
from torch import nn

LATE = "sca" + "le"

class Config:
    def __init__(self, scale=2.0):
        self.scale = scale
        self.other = 1.0

class Scale:
    def __init__(self, value):
        self.value = value
    def __truediv__(self, other): return Scale(self.value / other)
    def __mod__(self, other): return Scale(self.value % other)
    def __pow__(self, other): return Scale(self.value ** other)
    def __floordiv__(self, other): return Scale(self.value // other)
    def __lshift__(self, other): return Scale(self.value * 2 ** other)
    def __rshift__(self, other): return Scale(self.value / 2 ** other)

class BareNet(nn.Module):
    def __init__(self, read=None):
        super().__init__()
        torch.manual_seed(5)
        self.weight = nn.Parameter(torch.rand(8, 8))
        self.read = read
    def forward(self, source):
        return (source @ self.weight) * self.read()

@dataclasses.dataclass
class Data:
    scale: float = 2.0
    other: float = 1.0

config = Config()
'''


class Case(NamedTuple):
    """One case: the code before the model, the number that the forward reads, and the write of the program.

    model gives another model than the net of the number.  has_plan is False for
    a forward that gets no plan, whose calls must be right too.  undo puts the
    state of a library back, because the cases of a part share one process.
    """

    setup: str
    read: str
    change: str
    model: str = "BareNet(read)"
    has_plan: bool = True
    undo: str = "None"


def of_config(read: str, name: str = "scale", setup: str = "", has_plan: bool = True) -> Case:
    """A read of a number that a config holds under a name, and a write of it through the dict of the config."""
    return Case(f"{setup}\nvars(config)[{name!r}] = 2.0\nNAME = {name!r}", read, "vars(config).update({NAME: 5.0})",
                has_plan=has_plan)


def in_place(name: str, operator: str) -> Case:
    """An operator in place of a class, which the class gets after the plan."""
    return Case(f"start = Scale(6.0)\ndef step(number):\n    number {operator} 2\n    return number", "step(start).value",
                f"setattr(Scale, {name!r}, lambda self, other: Scale(100.0))")


KIND = "class Kind:\n    scale = 2.0\nthing = Kind()\n"
SLOTTED = "class Kind:\n    __slots__ = ('scale', 'other')\nthing = Kind()\nthing.scale = 2.0\n"
FIELDS = "@dataclasses.dataclass\nclass Row:\n    rate: float = 2.0\nrow = Row()\nfield = dataclasses.fields(Row)[0]\n"
BASES = "class Base:\n    pass\nclass Middle(Base):\n    pass\nclass Kind(Middle):\n    pass\nBase.scale = 2.0\nthing = Kind()\n"
ROWS = "first, second = Config(2.0), Config(3.0)\nfirst.rate, second.rate = 1.0, 2.0\n"
GETTER = "getter = operator.attrgetter(LATE)\n"
CHOOSE = """
def choose():
    match config:
        case PATTERN:
            return rate
    return 1.0
"""
# The keys have different lengths, so their order shows in a number too.
ORDER = "config.rates = collections.OrderedDict(a=2.0, bb=5.0, ccc=7.0, dddd=3.0)\n"
ROW = """
@dataclasses.dataclass
class Row:
    rates: list
"""
PAIR = """
class Pair:
    def __getitem__(self, place): return [2.0, 3.0][place]
    def __len__(self): return 2
thing = Pair()
def choose():
    match thing:
        case [scale, _]:
            return scale
    return 7.0
"""
TABLE = """
class Table:
    def get(self, key, default=None): return 2.0
    def __getitem__(self, key): return 2.0
    def __len__(self): return 1
    def keys(self): return ["scale"]
thing = Table()
def choose():
    match thing:
        case {"scale": scale}:
            return scale
    return 7.0
"""
OPTIONS = """
class Options(collections.abc.Mapping):
    def __getitem__(self, key): return {"scale": 2.0}[key]
    def __iter__(self): return iter(["scale"])
    def __len__(self): return 1
thing = Options()
def choose():
    match thing:
        case {"scale": scale}:
            return scale
    return 1.0
"""
SOURCE = """
class Source:
    def __iter__(self): return self
    def __next__(self): return 2.0
    def send(self, sent): return 2.0 * sent
source = Source()
def give():
    yield from source
def choose():
    given = give()
    next(given)
    return given.send(3.0)
"""
NUMBER = """
class Number:
    __array_ufunc__ = None
    def __rmul__(self, other): return float(other) * 3.0
thing, factor = Number(), np.float64(2.0)
"""
SUPER = """
class Base:
    scale0, scale1 = 2.0, 3.0
class Kind(Base):
    def rate(self, index): return getattr(super(), f"scale{index}")
thing = Kind()
"""
VIEW = """
class View:
    warm_scale, main_scale = 2.0, 3.0
    def __init__(self, stage): self.stage = stage
    def rate(self): return getattr(self, f"{self.stage}_scale")
"""
OWN = """
class Own(BareNet):
    gain_first, gain_last = 2.0, 3.0
    def __init__(self):
        super().__init__()
        self.config = config
        self.stage = "first"
        self.register_buffer("scale", torch.tensor(2.0))
    def forward(self, source):
        return (source @ self.weight) * {read}
"""
FUNCTION = """
class Double(torch.autograd.Function):
    @staticmethod
    def forward(ctx, source): return source * 2.0
    @staticmethod
    def backward(ctx, gradient): return gradient
"""
ACTING = """
class Acting(BareNet):
    def __init__(self):
        super().__init__()
        self.act = nn.ReLU()
    def forward(self, source):
        return self.act(source @ self.weight) * (2.0 if type(self.act).__name__ == 'ReLU' else 3.0)
"""
LAYERED = """
class Layered(BareNet):
    def __init__(self, read):
        super().__init__(read)
        self.layer = nn.LSTM(8, 8)
    def forward(self, source):
        return self.layer(source @ self.weight)[0] * self.read()
"""
OPERATOR = """
LIBRARY = torch.library.Library("late_writes", "DEF")
LIBRARY.define("scaled(Tensor source) -> Tensor")
class Scaled(BareNet):
    def forward(self, source): return torch.ops.late_writes.scaled(source @ self.weight)
"""
SUB = """
class Base(nn.Module):
    gain_first, gain_last = 2.0, 3.0
class Sub(Base):
    def __init__(self):
        super().__init__()
        self.weight, self.stage = nn.Parameter(torch.rand(8, 8)), "first"
    def forward(self, source):
        return (source @ self.weight) * getattr(super(), f"gain_{self.stage}")
"""


# A class with 900 functions, and one of them.
MANY_FUNCTIONS = ("class Kind:\n    pass\nfor place in range(900): setattr(Kind, f'step{place}', lambda self: 1.0)\n"
                  "read = Kind.step3")
# The same with a tuple of the functions, which a walk follows also when none of them ran.
HELD_FUNCTIONS = f"{MANY_FUNCTIONS}\nSTEPS = tuple(vars(Kind)[f'step{{place}}'] for place in range(900))"
# A model with many ops that reads the name of that function.
DEEP = ("\nclass Deep(BareNet):\n    def forward(self, source):\n"
        "        for _ in range(16): source = torch.tanh(source @ self.weight)\n"
        "        return source * (2.0 if read.__name__ == '<lambda>' and Kind else 3.0)")
# A function of C that no table holds, and a table of the program with it.  Each read of UNKNOWN gives it to code of C.
UNKNOWN_SETUP = "import atexit, re\nTABLE, PATTERN, words = {'forget': atexit.unregister}, re.compile('x'), ['b', 'a']\nEND = 't'"
UNKNOWN = {
    "in a dict as a key of a group": "list(itertools.groupby(words, TABLE['forget']))",
    "in a dict under a computed name": "list(itertools.groupby(words, TABLE['forge' + END]))",
    "as the first keyword": "list(itertools.groupby(key=atexit.unregister, iterable=words))",
    "as the last keyword": "PATTERN.sub(string='x', repl=atexit.unregister)",
    "after the pattern": "re.Pattern.sub(PATTERN, atexit.unregister, 'x')",
    "as a key that a methodcaller holds": "operator.methodcaller('sort', key=TABLE['forget'])(words[:1]) is None",
    "in a dict after a star": "min(*[[words]], key=TABLE['forge' + END])",
    "in a partial that a map calls": "next(map(functools.partial(max, key=TABLE['forget']), [words[:1]]))",
    "in a dict that iter() calls": "iter(TABLE['forget'], 1)",
}
# A class and an object that keep each question for ==, a hash or a truth, and a function whose module is the object.
LOUD = """
ASKED = []
class Kind(type):
    def __eq__(cls, other): return ASKED.append("== of a class") or cls is other
    def __hash__(cls): return ASKED.append("the hash of a class") or type.__hash__(cls)
class Loud(metaclass=Kind):
    scale = 2.0
    def __eq__(self, other): raise KeyError("==")
    def __bool__(self): raise KeyError("truth")
    def __len__(self): return 5
def helper(): return 1.0
thing = helper.__module__ = Loud()
"""
# Two objects that a function of C asks for a number.  No code of a forward names the second one.
PLACES = ("class Place:\n    def __init__(self, at): self.at = at\n    def __index__(self): return self.at\n"
          "    def rate_of(self, place): return place.at\nfirst, second = Place(2), Place(1)\n")
# A logger of the program, and a model with a buffer that stands on the logger too.
LOGGER = "import logging\nlog = logging.getLogger('a program that keeps values')\nfor name in ('scale', 'rates', 'config', 'table', 'count'): vars(log).pop(name, None)\n"
SHARED = """
class Shared(BareNet):
    def __init__(self):
        super().__init__()
        self.register_buffer("table", torch.full((8,), 2.0))
    def forward(self, source): return (source @ self.weight) * log.table
def make():
    model = Shared()
    log.table = model.table{alias}
    return model
"""
# A model with a view of its buffer and of its weight in some places.
ALIASED = """
PLACES, TABLE = types.SimpleNamespace(), {}
class Aliased(BareNet):
    def __init__(self, read):
        super().__init__(read)
        self.register_buffer("table", torch.full((8,), 2.0))
        self.alias = PLACES.alias = TABLE["alias"] = self.table.view(8)
        PLACES.other = self.weight.detach()
"""
# A forward that sets a ContextVar to the number of the config around a call.
CONTEXT = """
import contextvars
RATE = contextvars.ContextVar("rate")
def run(body):
    token = RATE.set(config.scale)
    try:
        return body()
    finally:
        RATE.reset(token)
"""
# A function of C that reads a name with no event.
FORMAT = "text = '{0.' + LATE + '}'\n"
# Three objects with an inner one each, whose number a key can read.
ROWS_OF_INNER = ("class Row:\n    def __init__(self, rate):\n        self.rate, self.inner = rate, Config(rate)\n"
                 "rows = (Row(1.0), Row(2.0), Row(3.0))")


def of_list(read: str, setup: str = "") -> Case:
    """A read of a list of the config, whose content changes in place.  No code of the forward holds its name."""
    return Case(f"config.rates, key = [2.0], 'ra' + 'tes'\n{setup}", read, "vars(config)['rates'].__setitem__(0, 5.0)")


def in_model(read: str, change: str) -> Case:
    """A read in the forward of a model of the program."""
    return Case(OWN.replace("{read}", read), "None", change, "Own()")


CASES: dict[str, Case] = {
    "name of an attribute": of_config("config.scale"),
    "name of a text": of_config("getattr(config, 'scale')"),
    "name with a dot": of_config("getattr(config, 'encoder.scale')", "encoder.scale"),
    "name with a hyphen in vars": of_config("vars(config)['lr-scale']", "lr-scale"),
    "name with a hyphen in __dict__": of_config("config.__dict__['lr-scale']", "lr-scale"),
    "name of a digit": of_config("config.__dict__.get('0', 1.0)", "0"),
    "name with a dot that is absent": Case("", "getattr(config, 'a.scale', 1.0)", "vars(config).update({'a.' + LATE: 5.0})"),
    "name with a dot in hasattr": Case("", "2.0 if hasattr(config, 'a.scale') else 1.0",
                                       "vars(config).update({'a.' + LATE: 5.0})"),
    "name that the forward builds": of_config("getattr(config, ''.join(['sc', 'ale']))"),
    "name that is absent": Case(KIND + "del Kind.scale", "getattr(thing, 'scale', 1.0)", "setattr(Kind, LATE, 5.0)"),
    "name that is absent in vars": Case("del config.scale", "2.0 if 'scale' in vars(config) else 3.0",
                                        "setattr(config, LATE, 5.0)"),
    "name that is absent in a try": Case(
        "del config.scale\ndef choose():\n    try:\n        return config.scale\n    except AttributeError:\n        return 1.0",
        "choose()", "setattr(config, LATE, 5.0)"),
    "name that a library computes": Case(
        "@dataclasses.dataclass(init=False, repr=False, eq=False)\nclass Rates:\n    scale: float = 2.0\nrates = Rates()",
        "sum(dataclasses.asdict(rates).values())", "setattr(rates, LATE, 5.0)"),
    "name of an object that the forward makes": Case(KIND + "part = 'ale'", "getattr(Kind(), f'sc{part}')",
                                                     "setattr(Kind, LATE, 5.0)"),
    "name in hasattr of such an object": Case(KIND + "del Kind.scale\npart = 'ale'",
                                              "2.0 if hasattr(Kind(), f'sc{part}') else 1.0", "setattr(Kind, LATE, 5.0)"),
    "name of a view": Case(VIEW, "View('warm').rate()", "setattr(View, 'warm_' + LATE, 5.0)"),
    "name of a view with a list": Case(VIEW.replace("2.0, 3.0", "[2.0], 3.0"), "View('warm').rate()[0]",
                                       "vars(View)['warm_' + LATE].__setitem__(0, 5.0)"),
    "computed name of an enum": Case(
        "class Mode(enum.Enum):\n    WARM = 1.0\nMode.WARM.scale, config.rate_warm, part = 2.0, Mode.WARM, 'warm'",
        "getattr(config, f'rate_{part}').scale", "setattr(Mode.WARM, LATE, 5.0)"),
    "computed name of a number with an attribute": Case(
        "class Rate(float): pass\nconfig.rate_warm, part = Rate(1.0), 'warm'\nconfig.rate_warm.scale = 2.0",
        "getattr(config, f'rate_{part}').scale", "setattr(config.rate_warm, LATE, 5.0)"),
    "computed name of a tuple of members": Case(
        "class Mode(enum.Enum):\n    WARM = 1.0\nMode.WARM.scale, config.rate_warm, part = 2.0, (Mode.WARM,), 'warm'",
        "getattr(config, f'rate_{part}')[0].scale", "setattr(Mode.WARM, LATE, 5.0)"),
    "computed name for a function of an earlier trace": Case(
        "config.inner, part, keeper, made = Config(), 'er', types.ModuleType('keeper'), []\n"
        "def load(*_):\n    if type(getattr) is types.FunctionType: keeper.read = getattr\n    return 1.0\n"
        "def make():\n    model = BareNet(load)\n    with CrucibleNative() as ctx, torch.no_grad():\n"
        "        ctx.enable_region_replay(model)\n        for _ in range(8):\n            model(torch.rand(4, 8)); ctx.flush()\n"
        "    return BareNet(lambda: keeper.read(config, f'inn{part}').scale)\nfrom crucible_native import CrucibleNative",
        "None", "setattr(config.inner, LATE, 5.0)", "make()"),
    "computed name of a function": Case(
        "def helper(): return 1.0\nhelper.rate_warm, part = 2.0, 'warm'", "getattr(helper, f'rate_{part}') * helper()",
        "setattr(helper, '__dict__', {'rate_' + 'warm': 5.0})"),
    "computed name of a part of a field": Case(
        "table = {'scale': 2.0}\n@dataclasses.dataclass\nclass Row:\n    rate: float = dataclasses.field(default=1.0, metadata=table)\n"
        "row, part = Row(), 'data'", "getattr(row.__dataclass_fields__['rate'], f'meta{part}')['scale']", "table.update(scale=5.0)"),
    "computed name of the fields of a class": Case(
        "table = {'scale': 2.0}\n@dataclasses.dataclass\nclass Row:\n    rate: float = dataclasses.field(default=1.0, metadata=table)\n"
        "row, part = Row(), 'fields'", "getattr(row, f'__dataclass_{part}__')['rate'].metadata['scale']", "table.update(scale=5.0)"),
    "name for an original getattr": Case("read_name, part = getattr, 'ale'", "read_name(config, f'sc{part}')",
                                         "setattr(config, LATE, 5.0)"),
    "name for an original getattr with its name": Case("getattr, part = getattr, 'ale'", "getattr(config, f'sc{part}')",
                                                       "setattr(config, LATE, 5.0)"),
    "name of super()": Case(SUPER, "thing.rate(0)", "setattr(Base, LATE + '0', 5.0)"),
    "name in a generator": of_config("sum(config.scale for _ in range(2))"),
    "name in a key": Case(ROWS, "sorted((first, second), key=lambda row: row.rate)[0].scale",
                          "setattr(second, 'ra' + 'te', 0.5)"),
    "name of a weak proxy": of_config("proxy.scale", setup="proxy = weakref.proxy(config)", has_plan=False),
    "name with a dot of an object": Case(
        "inner = Config()\nsetattr(config, 'encoder.settings', inner)", "getattr(config, 'encoder.settings').scale",
        "setattr(inner, LATE, 5.0)"),
    "name with a dot of a list": Case(
        "setattr(config, 'encoder.rates', [2.0])", "getattr(config, 'encoder.rates')[0]",
        "vars(config)['encoder.rates'].__setitem__(0, 5.0)"),
    "name with a dot of a function": Case(
        "def helper():\n    return 1.0\nsetattr(helper, 'a.scale', 2.0)", "getattr(helper, 'a.scale') * helper()",
        "setattr(helper, 'a.' + LATE, 5.0)"),
    "name of a stored getattr": Case("READ, part = getattr, 'ale'\nconfig.scale = [2.0]", "READ(config, f'sc{part}')[0]",
                                     "vars(config)[LATE].__setitem__(0, 5.0)"),
    "name in a formatter of a module": Case(
        "settings = types.ModuleType('settings')\nsettings.scale = 2.0", "float(string.Formatter().format('{0.scale}', settings))",
        "setattr(settings, LATE, 5.0)"),
    "key of a __dict__": of_config("config.__dict__.get(f'sc{part}', 1.0)", setup="part = 'ale'"),
    "key of a __dict__ with a list": Case(
        "config.rates_warm, stage = [2.0], 'warm'", "config.__dict__.get(f'rates_{stage}')[0]",
        "config.rates_warm.__setitem__(0, 5.0)"),
    "key of vars with a list": Case(
        "config.rates_warm, stage = [2.0], 'warm'", "vars(config).get('rates_%s' % stage, [1.0])[0]",
        "config.rates_warm.__setitem__(0, 5.0)"),
    "key of the __dict__ of super()": Case(
        "class Kind(Config):\n    def rate(self, key): return super().__dict__[key][0]\nthing, key = Kind([2.0]), LATE",
        "thing.rate(key)", "vars(thing)[LATE].__setitem__(0, 5.0)"),
    "key of a __dict__ by getattr": Case(
        "config.scale, key = [2.0], LATE", "getattr(config, '__dict__')[key][0]", "vars(config)[LATE].__setitem__(0, 5.0)"),
    "key of a stored get": Case(
        "config.scale, key = [2.0], LATE\nlook = vars(config).get", "look(key)[0]", "vars(config)[LATE].__setitem__(0, 5.0)"),
    "key of the globals": Case("RATE_WARM, stage = 2.0, 'WARM'", "globals().get(f'RATE_{stage}', 1.0)",
                               "globals().update({'RATE_' + 'WARM': 5.0})"),
    "key of the globals that is absent": Case("key = LATE", "globals().get(key, 1.0)", "globals().update({LATE: 5.0})"),
    "key of a module that is absent": Case(
        "settings, stage = types.ModuleType('settings'), 'warm'", "vars(settings).get(f'rate_{stage}', 1.0)",
        "setattr(settings, 'rate_' + 'warm', 5.0)"),
    "whole read of a module": Case(
        "key = 'in' + 'ner'\nclass Own(BareNet):\n    def forward(self, source):\n"
        "        return (source @ self.weight) * vars(self)[key].scale\n"
        "def make():\n    model = Own()\n    vars(model)[key] = Config()\n    return model",
        "None", "setattr(vars(model)[key], LATE, 5.0)", "make()"),
    "whole copy beside an LSTM": of_config("copy.copy(config).scale")._replace(
        setup=LAYERED + "NAME = 'scale'", model="Layered(read)"),
    "whole copy beside a dispatch": of_config(
        "copy.copy(config).scale * wrapped(config)",
        setup="@functools.singledispatch\ndef rate_of(value):\n    return 1.0\n"
              "@functools.wraps(rate_of)\ndef wrapped(value):\n    return 1.0"),
    "whole vars": of_config("vars(config)[''.join(['sc', 'ale'])]"),
    "whole items": of_config("sum(value for _, value in config.__dict__.items())"),
    "whole dir": Case(KIND, "float(len(dir(thing)))", "setattr(Kind, 'new' + LATE, 5.0)"),
    "whole keywords": of_config("dict(**config.__dict__)['scale']"),
    "whole copy": of_config("copy.copy(config).scale"),
    "whole deepcopy": of_config("vars(copy.deepcopy(config))['sc' + str('ale')]"),
    "whole pickle": of_config("float(len(pickle.dumps(config)))", has_plan=False),
    "whole state": of_config("config.__getstate__()['scale']"),
    "whole formatter": of_config("float(string.Formatter().format('{0.scale}', config))"),
    "whole asdict": of_config("dataclasses.asdict(config)['scale']", setup="config = Data()"),
    "whole replace": of_config("dataclasses.replace(config).scale", setup="config = Data()"),
    "whole compare": Case("one, two = Data(), Data()", "2.0 if one == two else 3.0", "setattr(two, LATE, 5.0)"),
    "whole repr": Case("one = Data()", "float(len(repr(one)))", "setattr(one, LATE, 5.12345)"),
    "whole compare in a library": Case("one, two = argparse.Namespace(rate=2.0), argparse.Namespace(rate=2.0)",
                                       "2.0 if one == two else 3.0", "setattr(two, 'la' + 'te', 1)"),
    "list of a class pattern": of_list("choose()", CHOOSE.replace("PATTERN", "Config(rates=[rate])")),
    "list of a class pattern by place": of_list(
        "choose()", "Config.__match_args__ = ('rates',)\n" + CHOOSE.replace("PATTERN", "Config([rate])")),
    "list by object.__getattribute__": of_list("object.__getattribute__(config, key)[0]"),
    "list by __getattribute__": of_list("config.__getattribute__(key)[0]"),
    "list by getattr_static": of_list("inspect.getattr_static(config, key)[0]"),
    "list by __getstate__": of_list("config.__getstate__()[key][0]"),
    "list by __reduce_ex__": of_list("config.__reduce_ex__(2)[2][key][0]"),
    "list by a copy": of_list("vars(copy.copy(config))[key][0]"),
    "list in equal namespaces": of_list(
        "2.0 if one == two else 3.0",
        "one, two = argparse.Namespace(rates=config.rates), argparse.Namespace(rates=[2.0])"),
    "list in equal data": of_list("2.0 if one == two else 3.0", ROW + "one, two = Row(config.rates), Row([2.0])"),
    "list in the text of data": of_list("2.0 if '2.0' in repr(one) else 3.0", ROW + "one = Row(config.rates)"),
    "list of a default": of_list("choose.__defaults__[0][0]", "def choose(rows=config.rates):\n    return rows[0]"),
    "list of a cell": of_list("choose.__closure__[0].cell_contents[0]",
                              "def make(rows):\n    return lambda: rows[0]\nchoose = make(config.rates)"),
    "list by the globals of a function": of_list(
        "choose.__globals__['config'].rates[0]", "def choose():\n    return 1.0")._replace(has_plan=False),
    "list in a list": Case("config.rates = [1.0, [2.0]]", "config.rates[1][0]", "config.rates[1].__setitem__(0, 5.0)"),
    "list in a tuple": Case("config.rates = (1.0, [2.0])", "config.rates[1][0]", "config.rates[1].__setitem__(0, 5.0)"),
    "list with an object": Case("config.rates = [Config()]", "config.rates[0].scale", "setattr(config.rates[0], LATE, 5.0)",
                                has_plan=False),
    "list with a dict": Case("config.rates = [{'a': 2.0}]", "config.rates[0]['a']", "config.rates[0].update(a=5.0)",
                             has_plan=False),
    "list with an equal item": Case("config.rates = [2.0]", "float(len(str(config.rates)))", "config.rates.__setitem__(0, 2)"),
    "list that grows": Case("config.rates = [2.0]", "float(len(config.rates))", "config.rates.append(1.0)"),
    "list of a class of lists": Case(
        "class Rates(list):\n    pass\nconfig.rates = Rates([2.0])", "config.rates[0]", "config.rates.__setitem__(0, 5.0)",
        has_plan=False),
    "list of a class with a slot": Case(
        "class Rates(list):\n    __slots__ = ('factor',)\nconfig.rates = Rates([1.0])\nconfig.rates.factor = 2.0",
        "config.rates[0] * config.rates.factor", "setattr(config.rates, 'fac' + 'tor', 5.0)", has_plan=False),
    "list of lists": Case("config.rates = [[2.0], (3.0, [4.0])]", "config.rates[1][1][0]", "config.rates[1][1].__setitem__(0, 5.0)"),
    "list in a list that the forward writes": Case(
        "config.rates = [[2.0]]\ndef choose():\n    config.rates[0][0] = config.other + 1.0\n    return config.rates[0][0]", "choose()",
        "setattr(config, 'other', 4.0)", has_plan=False),
    "lists with too many items together": Case(
        "config.rates, config.more = [2.0] * 200, [3.0] * 200", "config.rates[0] * config.more[0]",
        "config.rates.__setitem__(0, 5.0)", has_plan=False),
    "list that the forward writes": Case(
        "config.rates = [2.0]\ndef choose():\n    config.rates[0] = config.other + 1.0\n    return config.rates[0]", "choose()",
        "setattr(config, 'other', 4.0)", has_plan=False),
    "list past the most items": Case("config.rates = [2.0] * 5000", "config.rates[0]", "config.rates.__setitem__(0, 5.0)",
                                     has_plan=False),
    "order of the values": Case(ORDER, "next(iter(config.rates.values()))", "config.rates.move_to_end('a')"),
    "order of the keys": Case(ORDER, "float(len(next(iter(config.rates))))", "config.rates.move_to_end('a')"),
    "order of the items from the end": Case(
        ORDER, "list(config.rates.items())[-1][1]", "config.rates.move_to_end('dddd', last=False)"),
    "order backwards": Case(ORDER, "next(reversed(config.rates.values()))", "config.rates.move_to_end('a')"),
    "order between the first and the last": Case(
        ORDER, "list(config.rates.values())[1]", "config.rates.move_to_end('bb'), config.rates.move_to_end('dddd')"),
    "order of a class with its own iterator": Case(
        ORDER + "class Rates(collections.OrderedDict):\n    def __iter__(self): return iter(('a', 'bb'))\n"
                "config.rates = Rates(config.rates)\n",
        "list(collections.OrderedDict.values(config.rates))[0]", "config.rates.move_to_end('a')"),
    "order of a table in a dict": Case(
        ORDER + "config.rates = {'inner': config.rates}", "next(iter(config.rates['inner'].values()))",
        "config.rates['inner'].move_to_end('a')"),
    "order of a table of a model": Case(
        ORDER + "class Holding(BareNet):\n    def __init__(self):\n        super().__init__()\n"
                "        self.rates = config.rates\n    def forward(self, source):\n"
                "        return (source @ self.weight) * next(iter(self.rates.values()))",
        "None", "model.rates.move_to_end('a')", "Holding()"),
    "order of keys of other classes": Case(
        "config.rates = collections.OrderedDict({1: 2.0, None: 5.0, ('a', 2.0): 7.0, torch.float32: 3.0, float: 4.0})",
        "next(iter(config.rates.values()))", "config.rates.move_to_end(1)"),
    "order of keys with a hash of Python": Case(
        "class Kind(enum.Enum):\n    FIRST = 1\n    SECOND = 2\n"
        "config.rates = collections.OrderedDict({Kind.FIRST: 2.0, Kind.SECOND: 5.0})",
        "next(iter(config.rates.values()))", "config.rates.move_to_end(Kind.FIRST)", has_plan=False),
    "order that the forward changes": Case(
        ORDER + "def choose():\n    config.rates.move_to_end(next(iter(config.rates)))\n"
                "    return config.other + 1.0", "choose()", "setattr(config, 'other', 4.0)", has_plan=False),
    "order that the forward keeps": Case(
        ORDER + "def choose():\n    config.rates.move_to_end('dddd')\n    return next(iter(config.rates.values()))",
        "choose()", "config.rates.move_to_end('a')"),
    "order of too many keys": Case(
        f"config.rates = collections.OrderedDict((index, 2.0 + index) for index in range({_MOST_ITEMS + 1}))",
        "next(iter(config.rates.values()))", "config.rates.move_to_end(0)", has_plan=False),
    "order of the layers of an earlier file": Case(
        "class Stepping(BareNet):\n    def __init__(self):\n        super().__init__()\n"
        "        self.steps = nn.Sequential(nn.ReLU(), nn.Hardtanh(0.1, 2.0), nn.Softsign())\n"
        "        vars(self.steps)['_modules'] = collections.OrderedDict(self.steps._modules)\n"
        "    def forward(self, source):\n        return self.steps(source @ self.weight)",
        "None", "model.steps._modules.move_to_end('0'), model.steps._modules.move_to_end('1')", "Stepping()"),
    "library options of torch": Case(
        "", "float(torch._tensor_str.PRINT_OPTS.precision)", "torch.set_printoptions(precision=2)",
        undo="torch.set_printoptions(precision=4)"),
    "library options for a helper": Case(
        "def helper(module): return module.PRINT_OPTS.precision", "float(helper(torch._tensor_str))",
        "torch.set_printoptions(precision=2)", undo="torch.set_printoptions(precision=4)"),
    "library level of a logger": Case("import logging", "logging.root.level + 1.0", "logging.root.setLevel(35)",
                                      undo="logging.root.setLevel(30)"),
    "library dict of a class": Case(
        "", "float(len(torch.distributions.Normal.arg_constraints))", "torch.distributions.Normal.arg_constraints.update(more=1)",
        undo="torch.distributions.Normal.arg_constraints.pop('more')"),
    "library list of a class": Case("", "float(len(nn.Linear.__constants__))", "nn.Linear.__constants__.append('more')",
                                    undo="nn.Linear.__constants__.pop()"),
    "library list of the class of a layer": Case(
        "class Holding(BareNet):\n    def __init__(self):\n        super().__init__()\n        self.inner = nn.Linear(2, 2)\n"
        "    def forward(self, source):\n        return (source @ self.weight) * len(self.inner.__constants__)",
        "None", "nn.Linear.__constants__.append('more')", "Holding()", undo="nn.Linear.__constants__.pop()"),
    "library list of a module": Case("import sys", "float(len(sys.argv))", "sys.argv.append('more')", undo="sys.argv.pop()"),
    "library object of the program in a module": Case(
        "torch.utils.data.settings = types.SimpleNamespace(scale=2.0)", "torch.utils.data.settings.scale",
        "setattr(torch.utils.data.settings, LATE, 5.0)"),
    "library dict of the program in a module": Case(
        "torch.utils.data.settings = {'scale': 2.0}", "torch.utils.data.settings['scale']",
        "torch.utils.data.settings.update({LATE: 5.0})"),
    "library object with slots": Case("", "float(np.r_[1.0, 2.0].ndim)", "setattr(np.r_, 'nd' + 'min', 2)",
                                      undo="setattr(np.r_, 'ndmin', 1)"),
    "library object of C": Case(
        "import decimal", "float(decimal.DefaultContext.prec)", "setattr(decimal.DefaultContext, 'pr' + 'ec', 9)", has_plan=False,
        undo="setattr(decimal.DefaultContext, 'prec', 28)"),
    "library attribute of a function": Case(
        "nn.functional.relu.scale = 2.0", "nn.functional.relu.scale", "setattr(nn.functional.relu, LATE, 5.0)",
        undo="delattr(nn.functional.relu, 'scale')"),
    "library level by a method": Case(
        "import logging\nlogger = logging.getLogger('one.two')", "logger.getEffectiveLevel() + 1.0", "logging.root.setLevel(35)",
        undo="logging.root.setLevel(30)"),
    "library level that a cache holds": Case(
        "import logging\nlogger = logging.getLogger('one.two')", "logger.isEnabledFor(36) + 1.0", "logging.root.setLevel(45)",
        undo="logging.root.setLevel(30)"),
    "library level that ends for each logger": Case(
        "import logging\nlogger = logging.getLogger('one.two')", "logger.isEnabledFor(36) + 1.0", "logging.disable(50)",
        undo="logging.disable(0)"),
    "library level of a logger by its name": Case(
        "import logging", "logging.getLogger('one').getEffectiveLevel() + 1.0", "logging.getLogger('one').setLevel(35)",
        undo="logging.getLogger('one').setLevel(0)"),
    "library name of a level": Case(
        "import logging", "float(len(logging.getLevelName(35)))", "logging.addLevelName(35, 'a longer name')",
        undo="logging._levelToName.pop(35), logging._nameToLevel.pop('a longer name')"),
    "library table of the trees": Case(
        "from torch.utils import _pytree\nclass Pair:\n    pass\npair = Pair()", "float(len(_pytree.tree_leaves([pair, 1.0])))",
        "_pytree.register_pytree_node(Pair, lambda _: ([1, 2, 3], None), lambda *_: pair)"),
    "library table of the copies": Case(
        "import copyreg\nclass Pair:\n    first = 2.0\npair = Pair()", "copy.copy(pair).first",
        "copyreg.pickle(Pair, lambda _: (types.SimpleNamespace, ({'first': 5.0},)))"),
    "library set of the copies": Case(
        "class Pair:\n    def __copy__(self):\n        return types.SimpleNamespace(first=5.0)\n    first = 2.0\npair = Pair()",
        "copy.copy(pair).first", "copy._copy_atomic_types.add(Pair)"),
    "library log with a level": Case(
        "import logging\nlogger = logging.getLogger('one.two')", "(logger.debug('a line'), config.scale)[1]",
        "setattr(config, LATE, 5.0)"),
    "set of texts": Case("words = {'one', 'two'}", "float(len(words))", "words.add('three')"),
    "set of classes": Case("kinds = {int, str}", "2.0 if float in kinds else 1.0", "kinds.add(float)"),
    "set in another order": Case(
        "words = {f'word {index}' for index in range(5)}\nfirst = next(iter(words))", "float(next(iter(words)) == first)",
        "words.remove(first), words.update(f'more {index}' for index in range(40)), words.add(first),"
        " [words.remove(f'more {index}') for index in range(40)]"),
    "set of numbers": Case("rates = {1, 2}", "float(sum(rates))", "rates.add(5)"),
    "set with too many items": Case(
        "words = {f'word {index}' for index in range(300)}", "float(len(words))", "words.add('more')", has_plan=False),
    "set with an equal number": Case(
        "rates = {1, 2}", "2.0 if any(type(rate) is bool for rate in rates) else 1.0", "rates.remove(1), rates.add(True)"),
    "set of objects": Case("rows = {Config(2.0)}", "next(iter(rows)).scale", "setattr(next(iter(rows)), LATE, 5.0)", has_plan=False),
    "set with a class": Case("kinds = {Config}\nConfig.rate = 2.0", "next(iter(kinds)).rate", "setattr(Config, 'ra' + 'te', 5.0)",
                             undo="delattr(Config, 'rate')"),
    "library list with objects": Case(
        "import warnings", "float(len(warnings.filters))", "warnings.simplefilter('ignore', append=True)", has_plan=False,
        undo="warnings.filters.pop()"),
    "special __itruediv__": in_place("__itruediv__", "/="),
    "special __ifloordiv__": in_place("__ifloordiv__", "//="),
    "special __imod__": in_place("__imod__", "%="),
    "special __ipow__": in_place("__ipow__", "**="),
    "special __ilshift__": in_place("__ilshift__", "<<="),
    "special __irshift__": in_place("__irshift__", ">>="),
    "special __truediv__": Case("start = Scale(6.0)", "(start / 2.0).value",
                                "setattr(Scale, '__truediv__', lambda self, other: Scale(100.0))"),
    "special __itruediv__ of a tensor": Case(
        "class Dividing(BareNet):\n    def forward(self, source):\n        result = source @ self.weight\n        result /= 2.0\n"
        "        return result", "None", "setattr(torch.Tensor, '__itruediv__', lambda self, other: self * 10.0)", "Dividing()"),
    "special __getattr__": Case(BASES + "del Base.scale", "getattr(thing, 'scale', 2.0)",
                                "setattr(Base, '__getattr__', lambda self, name: 5.0)"),
    "special __getattr__ of a module": Case(
        "settings = types.ModuleType('settings')", "getattr(settings, 'rate', 2.0)",
        "setattr(settings, '__getattr__', lambda name: 5.0)"),
    "special __get__ of a value": Case("class Value(float):\n    pass\nclass Kind:\n    scale = Value(2.0)\nthing = Kind()",
                                       "float(thing.scale)", "setattr(Value, '__get__', lambda self, owner, cls=None: 5.0)"),
    "special __index__ of C": Case("config.scale = 2\nConfig.__index__ = functools.partial(getattr, config, LATE)",
                                   "float(operator.index(config))", "setattr(config, LATE, 5)"),
    "special __array_ufunc__": Case(NUMBER, "float(factor * thing)",
                                    "setattr(Number, '__array_ufunc__', lambda self, *args, **options: 40.0)"),
    "special get of a pattern": Case(OPTIONS, "choose()", "setattr(Options, 'g' + 'et', lambda self, key, default=None: 5.0)"),
    "special send": Case(SOURCE, "choose()", "setattr(Source, 'se' + 'nd', lambda self, sent: 40.0)"),
    "special items of an OrderedDict": Case(
        "class Rates:\n    def items(self): return [('scale', 2.0)]\nthing, key = Rates(), 'scale'",
        "collections.OrderedDict(thing)[key]", "setattr(Rates, 'ite' + 'ms', lambda self: [('scale', 5.0)])"),
    "special items of a repr": Case(
        "class Rates(collections.OrderedDict):\n    pass\nthing = Rates(scale=2.0)", "float(len(repr(thing)))",
        "setattr(Rates, 'ite' + 'ms', lambda self: [('a', 1), ('b', 2), ('c', 3)])"),
    "function attrgetter": of_config("getter(config)", setup=GETTER),
    "function attrgetter with a dot": of_config("getter(holder)", setup="holder = types.SimpleNamespace(config=config)\n"
                                                                        "getter = operator.attrgetter('config.' + LATE)"),
    "function attrgetter that the forward makes": Case(
        "from operator import attrgetter\nconfig.inner = inner = Config()", "attrgetter('inner.scale')(config)",
        "setattr(inner, LATE, 5.0)"),
    "function attrgetter of a list": Case(GETTER + "config.scale = [2.0]", "getter(config)[0]",
                                          "vars(config)[LATE].__setitem__(0, 5.0)"),
    "function attrgetter of a function": Case(GETTER + "def helper():\n    return 1.0\nhelper.scale = 2.0",
                                              "getter(helper) * helper()", "setattr(helper, LATE, 5.0)"),
    "function format in a map": of_config("float(next(map('{0.scale}'.format, [config])))"),
    "function format_map": of_config("float('{a.scale}'.format_map({'a': config}))"),
    "function format of a list": of_list("float('{0.rates[0]}'.format(config))"),
    "function format of a text of the program": Case(
        "config.inner, text = Config(), '{0.' + 'inner.' + LATE + '}'", "float(text.format(config))",
        "setattr(config.inner, LATE, 5.0)"),
    "function format of a class": Case(KIND, "float('{0.scale}'.format(Kind))", "setattr(Kind, LATE, 5.0)"),
    "function format of a function": Case("def helper(): return 1.0\nhelper.scale = 2.0", "float('{0.scale}'.format(helper))",
                                          "setattr(helper, LATE, 5.0)"),
    "function format of a list in a class": Case(
        KIND + "Kind.rates = [2.0]", "float('{0.rates[0]}'.format(thing))", "vars(Kind)['ra' + 'tes'].__setitem__(0, 5.0)"),
    "function format of a new object": Case("", "float('{0.scale}'.format(Config(config.scale)))", "setattr(config, LATE, 5.0)"),
    "function format of a model": in_model("float('{0.gain_first}'.format(self))", "setattr(Own, 'gain_fi' + 'rst', 5.0)"),
    "function format of a field in a field": Case(
        "config.own_part = Config(3)", "float(len('{0:{1.own_part.scale}}'.format('a', config)))",
        "setattr(config.own_part, LATE, 5)"),
    "function format of a class in a map": Case(
        "config.own_part = Config()", "float(next(map(str.format, ['{0.own_part.scale}'], [config])))",
        "setattr(config.own_part, LATE, 5.0)"),
    "function format of a special name": Case(
        "config.__doc__ = '2.0'", "float('{0.__doc__}'.format(config))", "setattr(config, '__do' + 'c__', '5.0')"),
    "function format of a slot": Case(
        "class Kind:\n    __slots__ = ('scale',)\nthing = Kind()\nthing.scale = 2.0", "float('{0.scale}'.format(thing))",
        "setattr(thing, LATE, 5.0)"),
    "function format of a set": Case("config.rates = {2.0}", "float(len('{0.rates}'.format(config)))",
                                     "vars(config)['ra' + 'tes'].add(5.0)"),
    "function dtype with fields": Case(
        "kind = np.dtype([('one', 'f4')])", "float(len(kind.names[0]))", "setattr(kind, 'names', ('longer',))", has_plan=False),
    "function dtype with no field": Case(
        "config.dtype = np.dtype('float32')", "float(config.dtype.itemsize)", "setattr(config, 'dt' + 'ype', np.dtype('float64'))"),
    "function format of a number": Case("", "float('{:.2f}'.format(config.scale))", "setattr(config, LATE, 5.0)"),
    "function dtype in a map": Case("config.dtype, make = np.dtype('float32'), np.dtype",
                                    "float(next(map(make, [config])).itemsize)", "setattr(config, 'dtype', np.dtype('float64'))",
                                    has_plan=False),
    "function map in a map": of_config("next(next(map(map, [getter], [[config]])))", setup=GETTER),
    "function behind a method": Case(
        "config.rate = types.MethodType(functools.partial(lambda held, _: held.inner.scale, config), 1)\nconfig.inner = Config()",
        "config.rate()", "setattr(config.inner, LATE, 5.0)"),
    "function behind a wrapper of torch": Case(
        "config.inner = Config()\nload = torch.no_grad()(functools.partial(lambda held: held.inner.scale, config))", "load()",
        "setattr(config.inner, LATE, 5.0)"),
    "function behind a __getattr__ of C": Case(
        "settings, table = types.ModuleType('settings'), {'scale': 2.0}\nsettings.__getattr__ = table.__getitem__",
        "settings.scale", "table.update({LATE: 5.0})"),
    "function by a partial of a key": Case(
        ROWS_OF_INNER, "next(map(functools.partial(max, key=operator.attrgetter('in' + 'ner.' + LATE)), [rows])).rate",
        "setattr(rows[0].inner, LATE, 9.0)"),
    "function by a partial in a pattern": Case(
        "import re\nconfig.inner = Config()", "float(re.sub('x', functools.partial(('{0.in' + 'ner.' + LATE + '}').format, config), 'x'))",
        "setattr(config.inner, LATE, 5.0)"),
    "function by a later factory": Case(
        "config.inner = Config()\ndef make():\n    table = collections.defaultdict()\n"
        "    table.default_factory = functools.partial(operator.attrgetter('in' + 'ner.' + LATE), config)\n    return table",
        "make()['a']", "setattr(config.inner, LATE, 5.0)", has_plan=False),
    "function by a name that a later argument writes": Case(
        ROWS_OF_INNER + "\ndef pick(rows):\n    key = operator.attrgetter('in' + 'ner.' + LATE)\n"
        "    return max(rows, key=key, default=(key := len))", "pick(rows).rate", "setattr(rows[0].inner, LATE, 9.0)",
        has_plan=False),
    "function by a name that a later call writes": Case(
        ROWS_OF_INNER + "\ndef swap(made): made.key = len\ndef pick():\n    made = Config()\n"
        "    made.key = operator.attrgetter('in' + 'ner.' + LATE)\n    return max(rows, key=made.key, default=swap(made))",
        "pick().rate", "setattr(rows[0].inner, LATE, 9.0)", has_plan=False),
    "function by a star and a key": Case(ROWS_OF_INNER, "max(*rows, key=lambda row: row.inner.scale).rate",
                                         "setattr(rows[0].inner, LATE, 9.0)"),
    "function of a memo that wraps itself": Case(
        "load = functools.lru_cache(lambda: config.scale)\nfunctools.update_wrapper(load, load)", "load()", "None", has_plan=False),
    "function of a memo with no name of its function": Case(
        "load = functools.lru_cache(lambda: config.scale)\ndel load.__wrapped__", "load()", "None", has_plan=False),
    "class of dicts with a slot": Case(
        "class Table(dict):\n    __slots__ = ('scale',)\ntable = Table()\ntable.scale = 2.0", "table.scale",
        "setattr(table, LATE, 5.0)"),
    "class of a number for an item": Case(
        "class Place:\n    at = 0\n    def __index__(self): return self.at\nplace, known = Place(), Place()\n"
        "pick = operator.itemgetter(place)", "pick((2.0, 5.0)) * (1.0 if known.at == 0 else 2.0)", "setattr(place, 'a' + 't', 1)"),
    "items of two getters": Case(
        PLACES + "picks = (operator.itemgetter(first), operator.itemgetter(second))",
        "picks[0]((2.0, 3.0, 5.0)) * picks[1]((2.0, 3.0, 5.0))", "setattr(second, 'a' + 't', 0)"),
    "arguments of two methodcallers": Case(
        PLACES + "third = Place(3)\ncalls = (operator.methodcaller('rate_of', first), operator.methodcaller('rate_of', second))",
        "float(calls[0](third) * calls[1](third))", "setattr(second, 'a' + 't', 5)"),
    "list behind a wrapper of torch": Case(
        "rows = [2.0]\nload = torch.no_grad()(functools.partial(lambda held: held[0], rows))", "load()", "rows.__setitem__(0, 5.0)"),
    "set behind a wrapper of torch": Case(
        "rows = {2.0}\nload = torch.no_grad()(functools.partial(lambda held: max(held), rows))", "load()", "rows.add(5.0)"),
    "function of C behind a wrapper of torch": Case(
        "rows = [2.0, 3.0]\nload = torch.no_grad()(rows.__getitem__)", "load(0)", "rows.__setitem__(0, 5.0)"),
    "getter behind a wrapper of torch": Case(
        "config.rates = [2.0]\nload = torch.no_grad()(operator.attrgetter('ra' + 'tes'))", "load(config)[0]",
        "vars(config)['ra' + 'tes'].__setitem__(0, 5.0)"),
    "slot of the model": Case(
        "class Slotted(BareNet):\n    __slots__ = ('rate',)\n    def forward(self, source): return (source @ self.weight) * self.rate\n"
        "slotted = Slotted()\nslotted.rate = 2.0", "None", "setattr(model, 'ra' + 'te', 5.0)", "slotted"),
    "slot of an object": Case(SLOTTED, "thing.scale", "setattr(thing, LATE, 5.0)"),
    "slot that is empty": Case(SLOTTED + "del thing.scale", "getattr(thing, 'scale', 1.0)", "setattr(thing, LATE, 5.0)"),
    "slot that gets empty": Case(SLOTTED, "getattr(thing, 'scale', 1.0)", "delattr(thing, LATE)"),
    "slot with a list": Case(SLOTTED + "thing.scale = [2.0]", "thing.scale[0]", "thing.scale.__setitem__(0, 5.0)"),
    "slot with an equal list": Case(
        SLOTTED + "thing.scale = [2.0]", "thing.scale[0]", "setattr(thing, LATE, [2.0]), getattr(thing, LATE).__setitem__(0, 5.0)"),
    "slot of an object in a slot": Case(
        SLOTTED + "thing.other = Kind()\nthing.other.scale = 2.0", "thing.other.scale", "setattr(thing.other, LATE, 5.0)"),
    "slot beside a dict": Case(
        "class Kind:\n    __slots__ = ('__dict__', 'scale')\nthing = Kind()\nthing.scale, thing.rate = 2.0, 3.0",
        "thing.scale * thing.rate", "setattr(thing, LATE, 5.0)"),
    "slot of a base": Case(
        SLOTTED + "class Second(Kind):\n    __slots__ = ('rate',)\nthing = Second()\nthing.scale, thing.rate = 2.0, 3.0",
        "thing.scale * thing.rate", "setattr(thing, LATE, 5.0)"),
    "slot of another class": Case(
        SLOTTED + "class Second:\n    __slots__ = ('rate',)\n    borrowed = Kind.scale\nsecond = Second()\nsecond.rate = 2.0",
        "second.rate", "setattr(second, 'ra' + 'te', 5.0)"),
    "proxy of a dict": Case(
        "table = {'scale': 2.0}\nproxy = types.MappingProxyType(table)", "proxy['scale']", "table.update({LATE: 5.0})"),
    "proxy of a class": Case(KIND + "space = vars(Kind)", "space['scale']", "setattr(Kind, LATE, 5.0)"),
    "slot by a copy": Case(SLOTTED, "copy.copy(thing).scale", "setattr(thing, LATE, 5.0)"),
    "slot that the forward writes": Case(
        SLOTTED + "def choose():\n    thing.scale = config.scale + 1.0\n    return thing.scale", "choose()", "setattr(config, LATE, 5.0)",
        has_plan=False),
    "class of an object with slots": Case(
        SLOTTED + "class Second:\n    __slots__ = ('other', 'scale')\n    rate = 5.0\nKind.rate = 2.0", "thing.rate",
        "setattr(thing, '__class__', Second)"),
    "field with a preset value": Case(FIELDS, "float(dataclasses.fields(row)[0].default)", "setattr(field, 'default', 5.0)"),
    "field with another name": Case(FIELDS, "float(len(dataclasses.fields(row)[0].name))", "setattr(field, 'name', 'longer name')"),
    "field of another kind": Case(FIELDS, "float(len(dataclasses.fields(row)))", "setattr(field, '_field_type', None)"),
    "slot that the code of torch reads": Case(
        "class Pool(nn.AdaptiveAvgPool1d):\n    __slots__ = ('output_size',)\n"
        + LAYERED.replace("nn.LSTM(8, 8)", "Pool(2)").replace("(source @ self.weight)[0]", "(source @ self.weight)"),
        "1.0", "setattr(model.layer, 'output_' + 'size', 4)", "Layered(read)"),
    "slot of the model by a function of C": Case(
        "class Slotted(BareNet):\n    __slots__ = ('rate',)\n    def forward(self, source):\n"
        "        return (source @ self.weight) * object.__getattribute__(self, FIELD)\nFIELD = 'ra' + 'te'\nslotted = Slotted()\n"
        "slotted.rate = 2.0", "None", "setattr(model, FIELD, 5.0)", "slotted"),
    "slot of the model by a stored reader": Case(
        "class Slotted(BareNet):\n    __slots__ = ('rate',)\n    def forward(self, source):\n"
        "        return (source @ self.weight) * ask(self, FIELD)\nFIELD, ask = 'ra' + 'te', getattr\nslotted = Slotted()\n"
        "slotted.rate = 2.0", "None", "setattr(model, FIELD, 5.0)", "slotted"),
    "slot of a layer that the forward does not read": Case(
        "class Slotted(BareNet):\n    __slots__ = ('rate',)", "config.scale", "setattr(config, LATE, 5.0)", "Slotted(read)"),
    "name on a memo": Case(
        "@functools.cache\ndef load():\n    return 1.0\nload.scale = 2.0", "load() * load.scale", "setattr(load, LATE, 5.0)"),
    "name on a partial": Case("call = functools.partial(float, 1)\ncall.scale = 2.0", "call() * call.scale", "setattr(call, LATE, 5.0)"),
    "name on a wrapper of torch over a partial": Case(
        "load = torch.no_grad()(functools.partial(float, 1))\nload.scale = 2.0", "load() * load.scale", "setattr(load, LATE, 5.0)"),
    "function under a wrapper of torch": Case(
        "rows = [2.0]\nload = torch.no_grad()(functools.partial(lambda held: held[0], rows))", "load.__wrapped__()",
        "rows.__setitem__(0, 5.0)"),
    "function under a wrapper of torch by inspect": Case(
        "rows = [2.0]\nload = torch.no_grad()(functools.partial(lambda held: held[0], rows))", "inspect.unwrap(load)()",
        "rows.__setitem__(0, 5.0)"),
    "late name on a wrapper of torch over a partial": Case(
        "load = torch.no_grad()(functools.partial(float, 2))", "load() * getattr(load, 'scale', 1.0)", "setattr(load, LATE, 5.0)"),
    "late name on a wrapper of torch": Case(
        "@torch.no_grad()\ndef load(): return 2.0", "load() * getattr(load, 'scale', 1.0)", "setattr(load, LATE, 5.0)"),
    "name on a wrapper of torch": Case(
        "@torch.no_grad()\ndef load():\n    return 1.0\nload.scale = 2.0", "load() * load.scale", "setattr(load, LATE, 5.0)"),
    "function map of a stored list of functions": Case(
        "config.inner, calls = Config(), ['{0.inner.scale}'.format]", "float(next(next(map(map, calls, [[config]]))))",
        "setattr(config.inner, LATE, 5.0)", has_plan=False),
    "function map of a function that no table holds": Case(
        "import json\nencode = json.encoder.encode_basestring", "float(len(next(next(map(map, [encode], [['ab']])))))",
        "globals().update(encode=str)", has_plan=False),
    # The code of these calls shows a list with the function, so the walk must watch each argument as a whole (_keep_whole).
    "function in a list that lists the classes": Case(
        "class Kind: pass\nclasses_of = type.__subclasses__", "2.0 + len(next(next(map(map, [classes_of], [[Kind]]))))",
        "globals().update(late=type('Late', (Kind,), {}))", has_plan=False),
    "function in a list with a special name": Case(
        "config.__doc__, ask = '2.0', getattr", "float(next(next(map(map, [ask], [[config]], [['__doc__']]))))",
        "setattr(config, '__do' + 'c__', '5.0')", has_plan=False),
    "function in a list with a tensor": Case(
        "config.table = torch.zeros(2, 3)", "float(next(next(map(map, [len], [[config.table]]))))", "config.table.resize_(5, 3)",
        has_plan=False),
    "function that no table holds": Case(
        "", "2.0 if functools.cmp_to_key(lambda first, second: 0)(1) else 1.0", "None", has_plan=False),
    "function of a log": Case(
        "import logging\nheard = logging.getLogger('late writes')\nheard.propagate = False\nheard.addHandler(logging.NullHandler())",
        "config.scale if heard.warning('rate %s', 1) is None else 1.0", "setattr(config, LATE, 5.0)"),
    "stored caller with an object": Case(
        "call, text, config.inner = operator.methodcaller('format', config), '{0.inner.' + LATE + '}', Config()", "float(call(text))",
        "setattr(config.inner, LATE, 5.0)", has_plan=False),
    "stored caller with a list": Case(
        "rows, pairs = [2.0], {(2.0,): 1}\ncall = operator.methodcaller('__eq__', rows)", "3.0 if call([2.0]) is True else 1.0",
        "rows.__setitem__(0, 5.0)"),
    "stored descriptor of a dict": Case(
        "read_dict, config.rates, key = vars(Config)['__dict__'], [2.0], 'ra' + 'tes'", "read_dict.__get__(config)[key][0]",
        "vars(config)['rates'].__setitem__(0, 5.0)"),
    "stored reader of any object": Case(
        "ask, config.rates, key = object.__getattribute__, [2.0], 'ra' + 'tes'", "ask(config, key)[0]",
        "vars(config)['rates'].__setitem__(0, 5.0)"),
    "special method that reads names": Case(
        "config.rates, key = [2.0], 'ra' + 'tes'\nclass Kind:\n    __getitem__ = config.__getattribute__\nthing = Kind()",
        "thing[key][0]", "vars(config)['rates'].__setitem__(0, 5.0)"),
    "function map in a reduce": of_config("next(functools.reduce(map, ([config],), getter))", setup=GETTER),
    "function map by its constructor": of_config("next(map.__new__(map, getter, [config]))", setup=GETTER),
    "function methodcaller by a name of the data": Case(
        "class Rater:\n    def __init__(self, rows): self.rows = rows\n    def __call__(self): return self.rows[0]\n"
        "known, rows, name = Rater((1.0,)), [2.0], 'pi' + 'ck'\nvars(config)[name] = Rater(rows)",
        "known() * operator.methodcaller(name)(config)", "rows.__setitem__(0, 5.0)"),
    "function methodcaller of a module": Case(
        "import os\nfolder = os.open('.', os.O_RDONLY)", "2.0 if operator.methodcaller('get_inheritable', folder)(os) else 1.0",
        "os.set_inheritable(folder, True)", has_plan=False),
    "function methodcaller of a module in a map": Case(
        "import os\nfolder = os.open('.', os.O_RDONLY)", "2.0 if next(map(operator.methodcaller('get_inheritable', folder), [os])) else 1.0",
        "os.set_inheritable(folder, True)", has_plan=False),
    "function methodcaller of a sum": of_config("operator.methodcaller('sum', 0)(torch.ones(2, 8)) * config.scale"),
    "function methodcaller of an array in a map with an object": Case(
        "class Kind:\n    __array_interface__ = np.array([2.0]).__array_interface__\nthing, kept = Kind(), np.array([5.0])",
        "float(next(map(operator.methodcaller('clip', 0.0, thing), [np.full(1, 9.0)]))[0])",
        "setattr(Kind, '__array_inter' + 'face__', kept.__array_interface__)", has_plan=False),
    "function methodcaller of a tuple with an object": Case(
        "rows = (config,)", "2.0 if operator.methodcaller('__contains__', config)(rows) else 3.0", "globals().update(rows=())"),
    "function methodcaller of a state in a map": Case(
        "config.inner = Config()", "next(map(operator.methodcaller('__reduce_ex__', 2), [config]))[2]['inner'].scale",
        "setattr(config.inner, LATE, 5.0)", has_plan=False),
    "function methodcaller of a call in a map": Case(
        "import sys\nask, limit = sys.getrecursionlimit, sys.getrecursionlimit()",
        "2.0 if next(map(operator.methodcaller('__call__'), [ask])) == limit else 5.0", "sys.setrecursionlimit(limit + 1)", has_plan=False),
    "function methodcaller of a program": Case(
        "class Rater:\n    rows = [2.0]\n    def pick(self): return self.rows[0]\nthing = Rater()", "operator.methodcaller('pick')(thing)",
        "Rater.rows.__setitem__(0, 5.0)"),
    "function methodcaller of a text in a map": Case(
        "words = ['Ab']", "float(len(next(map(operator.methodcaller('replace', 'A', 'cc'), words))))", "words.__setitem__(0, 'AAb')"),
    "function that reads a state in a map": Case(
        "import sys\nask, limit = sys.getrecursionlimit, sys.getrecursionlimit()", "2.0 if next(itertools.starmap(ask, [()])) == limit else 5.0",
        "sys.setrecursionlimit(limit + 1)", has_plan=False),
    "function of numpy with two numbers": of_config("float(np.power(config.scale, 2))"),
    "function of numpy with a size": in_model("float(np.power(source.shape[-1] / 4, self.config.scale))", "setattr(config, LATE, 5.0)"),
    "function of numpy with an item of a shape": in_model(
        "float(np.power(source.shape[source.ndim - 1] / 4, self.config.scale)) * float(np.add(source.shape[source.ndim - 2], 0.0))",
        "setattr(config, LATE, 5.0)"),
    "function of numpy with a list": Case("rows = [2.0, 3.0]", "float(np.array(rows)[0])", "rows.__setitem__(0, 5.0)"),
    "function of numpy with a list of the call": of_config("float(np.array([config.scale, 1.0, 2.0])[0])"),
    "function of numpy with an object": Case(
        "class Kind:\n    __array_interface__ = np.array([2.0]).__array_interface__\nthing, kept = Kind(), np.array([5.0])",
        "float(np.add(thing, 0.0)[0])", "setattr(Kind, '__array_inter' + 'face__', kept.__array_interface__)", has_plan=False),
    "function of numpy in Python with an object": Case(
        "class Kind:\n    __array_interface__ = np.array([2.0]).__array_interface__\nthing, kept = Kind(), np.array([5.0])",
        "float(np.asmatrix(thing)[0, 0])", "setattr(Kind, '__array_inter' + 'face__', kept.__array_interface__)", has_plan=False),
    "function of numpy with an array": Case("table = np.array([2.0])", "float(np.add(table, 0.0)[0])", "table.__setitem__(0, 5.0)",
                                            has_plan=False),
    "function of numpy with one number": of_config("float(np.sqrt(config.scale))"),
    "function of numpy with an array and a keyword": of_config("float(np.triu(np.full((2, 2), config.scale), k=1)[0, 1])"),
    "function of numpy with arrays": of_config(
        "float(np.concatenate([np.full(2, config.scale), np.arange(4)]).astype(np.float32).reshape(3, 2)[0, 0])"),
    "function of numpy with an array after the first one": of_config(
        "float(np.multiply(1.0, np.arange(3) * config.scale)[1] + np.outer(np.arange(2), np.arange(2))[0, 0])"),
    "function of numpy with a list that the forward makes": of_config(
        "float(np.mean([rate * config.scale for rate in (0.5, 1.5)]))"),
    "function of numpy with the result of a call": Case(
        "class Kind:\n    __array_interface__ = np.array([2.0]).__array_interface__\nthing, kept = Kind(), np.array([5.0])\n"
        "def pick(): return thing", "float(np.add(0.0, pick())[0])",
        "setattr(Kind, '__array_inter' + 'face__', kept.__array_interface__)", has_plan=False),
    "row of an array": Case(
        "table = np.array([(2.0, 1)], dtype=[('rate', 'f8'), ('depth', 'i4')])\nconfig.row = table[0]", "float(config.row['rate'])",
        "table['rate'].fill(5.0)", has_plan=False),
    "row of a record array in a pair": Case(
        "table = np.rec.array([(2.0,)], dtype=[('rate', 'f8')])\npair = (table[0], 1)", "float(pair[0].rate)",
        "table['rate'].fill(5.0)", has_plan=False),
    "row of an array that the forward makes": of_config("float(np.array([(config.scale, 1)], dtype=[('rate', 'f8'), ('depth', 'i4')])[0]['rate'])"),
    "text of an array for np.r_": Case("TABLE = np.array([[2.0]])", "float(np.r_['TABLE'][0, 0])", "TABLE.fill(5.0)", has_plan=False),
    "numbers for np.r_": of_config("float(np.r_[config.scale, 1.0][0])"),
    "function of numpy with an item beside an object": Case(
        "table = {'max': 2.0, 'inner': config}", "float(np.clip(9.0, 0.0, table['max']))", "table.update({'max': 5.0})"),
    "function of numpy with a number of numpy": of_config("(lambda rate: float(np.add(0.0, rate * 0.5)))(np.sqrt(config.scale))"),
    "function in a pattern before a later call": Case(
        "import re\nPATTERN, words = re.compile('a'), ['Ab']", "float(len(PATTERN.sub(lambda found: 'bb', words[0].lower())))",
        "words.__setitem__(0, 'Aab')"),
    "function of numpy with arrays of the program": Case(
        "rows = [np.array([2.0])]", "float(np.concatenate(rows, axis=0)[0])", "rows[0].fill(5.0)", has_plan=False),
    "function of numpy with an array of the program after a number": Case(
        "rows = (np.array([2.0]), 1)", "float(np.add(0.0, rows[0])[0])", "rows[0].fill(5.0)", has_plan=False),
    "function of numpy with an object after a number": Case(
        "class Kind:\n    __array_interface__ = np.array([2.0]).__array_interface__\nthing, kept = Kind(), np.array([5.0])",
        "float(np.add(0.0, thing)[0])", "setattr(Kind, '__array_inter' + 'face__', kept.__array_interface__)", has_plan=False),
    "function as a factory of a dict": of_config("collections.defaultdict(FACTORY)['k']",
                                                 setup="FACTORY = functools.partial(getattr, config, LATE)"),
    "function as a key of a heap": Case(ROWS + "getter = operator.attrgetter('ra' + 'te')",
                                        "heapq.nsmallest(1, (first, second), key=getter)[0].scale",
                                        "setattr(second, 'ra' + 'te', 0.5)", has_plan=False),
    "function as a key of a group": Case(ROWS + "second.rate = 1.0\ngetter = operator.attrgetter('ra' + 'te')",
                                         "float(len(list(itertools.groupby((first, second), getter))))",
                                         "setattr(second, 'ra' + 'te', 0.5)"),
    "key by a method of a dict": Case("words = {'b': 2.0, 'a': 1.0}", "words[max(words, key=words.get)]", "words.update(a=5.0)"),
    "key by an itemgetter": Case("rows, place = ((1, 2.0), (2, 1.0)), 1", "max(rows, key=operator.itemgetter(place))[1]",
                                 "globals().update(place=0)"),
    "key by an itemgetter of the program": Case("rows, pick = ((1, 2.0), (2, 1.0)), operator.itemgetter(1)",
                                                "max(rows, key=pick)[1]", "globals().update(pick=operator.itemgetter(0))"),
    "key by len": Case(
        "class Box:\n    def __init__(self, size): self.size = size\n    def __len__(self): return self.size\nboxes = (Box(2), Box(3))",
        "float(sorted(boxes, key=len, reverse=True)[0].size)", "setattr(Box, '__len__', lambda box: 10 - box.size)"),
    "key by a method of a class": Case("rows = ['B', 'a']", "2.0 if sorted(rows, key=str.lower)[0] == 'a' else 3.0",
                                       "rows.__setitem__(1, 'C')"),
    "key by an attrgetter": Case(ROWS, "max((first, second), key=operator.attrgetter('rate')).scale", "setattr(second, 'rate', 0.5)"),
    "key by a method of the program": Case(
        ROWS + "class Judge:\n    def score(self, row): return row.rate\njudge = Judge()",
        "max((first, second), key=judge.score).scale", "setattr(Judge, 'score', lambda self, row: -row.rate)"),
    "key by an attribute in the place of a method": Case(
        ROWS + "class Judge:\n    def score(self, row): return row.rate\njudge = Judge()\njudge.score = lambda row: row.rate",
        "max((first, second), key=judge.score).scale", "setattr(judge, 'score', lambda row: -row.rate)"),
    "key by a function of numpy": of_config("max((1.0, config.scale), key=np.sqrt)"),
    "key by a computed getter": Case(ROWS + "name = 'ra' + 'te'", "max((first, second), key=operator.attrgetter(name)).scale",
                                     "setattr(second, name, 0.5)"),
    "stored method of a list": Case("rows = [2.0]\nget = rows.__getitem__", "get(0)", "rows.__setitem__(0, 5.0)"),
    "stored method of a tuple with a list": Case("rows = [2.0]\nget = (rows,).__getitem__", "get(0)[0]", "rows.__setitem__(0, 5.0)"),
    "stored length of a list": Case("rows = [2.0, 3.0]\nlength = rows.__len__", "float(length())", "rows.append(4.0)"),
    "stored test of a list": Case("rows = [2.0, 3.0]\nhas = rows.__contains__", "2.0 if has(7.0) else 3.0", "rows.append(7.0)"),
    "stored method of an array": Case("table = np.array([2.0])\nitem = table.item", "item(0)", "table.__setitem__(0, 5.0)",
                                      has_plan=False),
    "stored reader of a config": of_config("ask(NAME)", setup="ask = config.__getattribute__"),
    "stored getter of a dict": Case("get_dict, config.rates, key = operator.attrgetter('__dict__'), [2.0], 'ra' + 'tes'",
                                    "get_dict(config)[key][0]", "vars(config)['rates'].__setitem__(0, 5.0)"),
    "stored caller of a state": Case("state_of, config.rates, key = operator.methodcaller('__getstate__'), [2.0], 'ra' + 'tes'",
                                     "state_of(config)[key][0]", "vars(config)['rates'].__setitem__(0, 5.0)", has_plan=False),
    "stored field of a class": Case(
        "ask, config.rates, key = vars(Config)['__dict__'].__get__, [2.0], 'ra' + 'tes'", "ask(config)[key][0]",
        "vars(config)['rates'].__setitem__(0, 5.0)"),
    "computed name of a dict": Case("config.rates, key = [2.0], 'ra' + 'tes'", "getattr(config, '__di' + str('ct__'))[key][0]",
                                    "vars(config)['rates'].__setitem__(0, 5.0)"),
    "stored method up to an end": Case("rows = [1.0, 2.0]", "float(len(list(iter(rows.copy().pop, 1.0))))", "rows.append(3.0)"),
    **{f"unknown function {name}": Case(UNKNOWN_SETUP, f"2.0 if {read} else 1.0", "None", has_plan=False)
       for name, read in UNKNOWN.items()},
    "special method that no table holds": Case(
        FORMAT + "class Kind:\n    __getitem__ = text.format\nthing = Kind()", "float(thing[config])",
        "setattr(config, LATE, 5.0)", has_plan=False),
    "special method of a class that the forward calls": Case(
        FORMAT + "class Base:\n    __getitem__ = text.format\nclass Kind(Base): pass", "float(Kind()[config])",
        "setattr(config, LATE, 5.0)", has_plan=False),
    "special method of a metaclass that no table holds": Case(
        FORMAT + "class Meta(type):\n    __getitem__ = text.format\nclass Kind(metaclass=Meta): pass", "float(Kind[config])",
        "setattr(config, LATE, 5.0)", has_plan=False),
    "special method of the metaclass of an object": Case(
        FORMAT + "class Meta(type):\n    __getitem__ = text.format\nclass Kind(metaclass=Meta): pass\nthing = Kind()",
        "float(type(thing)[config])", "setattr(config, LATE, 5.0)", has_plan=False),
    "special method of the model that no table holds": Case(
        FORMAT + "class Late(BareNet):\n    __getitem__ = text.format\n    def forward(self, source):\n"
        "        return (source @ self.weight) * float(self[config])", "None", "setattr(config, LATE, 5.0)", "Late()",
        has_plan=False),
    "special method of a class that another function calls": Case(
        FORMAT + "class Kind:\n    __getitem__ = text.format\ndef show(): return Kind()[config]\nBareNet.show = lambda self: show()",
        "config.scale", "setattr(config, LATE, 5.0)"),
    "special method of a class that another function reads first": Case(
        FORMAT + "class Kind:\n    __getitem__ = text.format\ndef show(): return Kind()[config]\nBareNet.show = lambda self: show()\n"
        "thing = Kind()", "float(thing[config])", "setattr(config, LATE, 5.0)", has_plan=False),
    "special method of a class of tensors": Case(
        "class Own(torch.Tensor):\n    __torch_function__ = torch._C._disabled_torch_function_impl",
        "config.scale if config.other else Own([2.0])", "setattr(config, LATE, 5.0)"),
    # The classes of pybind11 have their special methods from C.
    "special method of a class of an extension": Case(
        "try: from optree import PyTreeSpec\nexcept ImportError: PyTreeSpec = int",
        "config.scale if not isinstance(config, PyTreeSpec) else 1.0", "setattr(config, LATE, 5.0)"),
    "special method that calls a key": Case(
        "class Kind:\n    __call__ = max\n    scale = 2.0\nthing = Kind()", "thing(1.0, 0.5) * thing.scale", "setattr(Kind, LATE, 5.0)"),
    "accessor that is a getter": Case(
        "class Kind(Config):\n    rate = property(operator.attrgetter('ro' + 'ws'))\nthing = Kind()\nthing.rows = [2.0]",
        "thing.rate[0]", "vars(thing)['ro' + 'ws'].__setitem__(0, 5.0)"),
    "accessor that is a partial": Case(
        "inner = Config()\nclass Kind(Config):\n    rate = property(functools.partial(getattr, inner, LATE))\nthing = Kind()",
        "thing.rate", "setattr(inner, LATE, 5.0)"),
    "accessor that is a memo": Case(
        "class Kind(Config):\n    @property\n    @functools.cache\n    def rates(self): return [2.0]\nthing = Kind()",
        "thing.rates[0]", "thing.rates.__setitem__(0, 5.0)", has_plan=False),
    "accessor that is a memo of a number": Case(
        "class Kind(Config):\n    @property\n    @functools.cache\n    def rate(self): return config.scale\nthing = Kind()\nthing.rate\n"
        "config.scale = 5.0", "thing.rate", "Kind.rate.fget.cache_clear()"),
    "accessor that no table holds": Case(
        "text = '{0.' + LATE + '}'\nclass Kind(Config):\n    rate = property(text.format)\nthing = Kind()", "float(thing.rate)",
        "setattr(thing, LATE, 5.0)", has_plan=False),
    "special method that is one of a list": Case(
        "rows = [2.0, 3.0]\nclass Kind:\n    __len__ = rows.__len__\nthing = Kind()", "float(len(thing))", "rows.append(4.0)"),
    "factory of a field": Case(
        "rows = [2.0]\n@dataclasses.dataclass\nclass Row:\n    rates: list = dataclasses.field(default_factory=rows.copy)",
        "Row().rates[0]", "rows.__setitem__(0, 5.0)"),
    "factory of a field that is a partial": Case(
        "rows = [2.0]\n@dataclasses.dataclass\nclass Row:\n    rates: list = dataclasses.field("
        "default_factory=functools.partial(list, rows))", "Row().rates[0]", "rows.__setitem__(0, 5.0)"),
    "factory of a dict that reads a state": Case(
        "import sys\nlimit, table = sys.getrecursionlimit(), collections.defaultdict(sys.getrecursionlimit)",
        "2.0 if table.copy()['late'] == limit else 5.0", "sys.setrecursionlimit(limit + 1)", has_plan=False),
    "factory of a dict that is a method": Case(
        "rows = [2.0]\ntable = collections.defaultdict(rows.copy)", "table.copy()['late'][0]", "rows.__setitem__(0, 5.0)"),
    "enum by its name": Case("class Mode(enum.Enum):\n    FIRST = [2.0]\nkey = 'FIR' + 'ST'", "Mode[key].value[0]",
                             "Mode.FIRST.value.__setitem__(0, 5.0)"),
    "enum with a metaclass of the program": Case(
        "class Meta(enum.EnumType): pass\nclass Mode(enum.Enum, metaclass=Meta):\n    FIRST = [2.0]\nkey = 'FIR' + 'ST'",
        "Mode[key].value[0]", "Mode.FIRST.value.__setitem__(0, 5.0)"),
    "layer over one of torch with a list": Case(
        "class Pool(nn.AdaptiveAvgPool1d):\n    def forward(self, source): return super().forward(source)\n"
        + LAYERED.replace("nn.LSTM(8, 8)", "Pool([2])").replace("(source @ self.weight)[0]", "(source @ self.weight)"),
        "1.0", "vars(model.layer)['output_' + 'size'].__setitem__(0, 4)", "Layered(read)"),
    "layer of torch with a list": Case(
        LAYERED.replace("nn.LSTM(8, 8)", "nn.AdaptiveAvgPool1d([2])").replace("(source @ self.weight)[0]", "(source @ self.weight)"),
        "1.0", "vars(model.layer)['output_' + 'size'].__setitem__(0, 4)", "Layered(read)"),
    "annotations of a function": Case(
        "def helper(rate: 2.0 = 1.0): return rate\nhelper.__annotations__", "float(helper.__annotations__['rate']) * helper()",
        "helper.__annotations__.update(rate=5.0)"),
    # The walk reaches the function before the code that asks for its annotations.
    "annotations that another function reads": Case(
        "def helper(rate: 2.0): return rate\ndef pick(): return helper.__annotations__['rate']", "pick() if helper else 1.0",
        "helper.__annotations__.update(rate=5.0)"),
    "annotations of a class": Case("class Kind:\n    rate: 2.0\nKind.__annotations__", "float(Kind.__annotations__['rate'])",
                                   "Kind.__annotations__.update(rate=5.0)"),
    "annotations beside keyword defaults": Case(
        "def helper(*, rate: 2.0 = 1.0): return rate\nhelper.__annotations__", "float(helper.__annotations__['rate']) * helper()",
        "helper.__annotations__.update(rate=5.0)"),
    "annotations by a computed name": Case(
        "def helper(rate: 2.0 = 1.0): return rate\nfield = '__annota' + 'tions__'", "float(getattr(helper, field)['rate']) * helper()",
        "helper.__annotations__.update(rate=5.0)"),
    "annotations that a class gets": Case(
        "class Kind: pass\nKind.__annotations__ = {'rate': [2.0]}", "Kind.__annotations__['rate'][0]",
        "Kind.__annotations__['rate'].__setitem__(0, 5.0)"),
    "annotations beside ones that raise": Case(
        "def helper(rate: no_such_name = 1.0): return rate\ndef other(rate: 2.0): pass",
        "float(other.__annotations__['rate']) * helper()", "other.__annotations__.update(rate=5.0)"),
    "annotations of a union": Case(
        "class Row:\n    rates = [2.0]\ndef helper(row: Row | None = None): return 1.0",
        "helper.__annotations__['row'].__args__[0].rates[0]", "Row.rates.__setitem__(0, 5.0)"),
    "annotations of a list of a class": Case(
        "class Row:\n    rates = [2.0]\ndef helper(rows: list[Row] = ()): return 1.0",
        "helper.__annotations__['rows'].__args__[0].rates[0]", "Row.rates.__setitem__(0, 5.0)"),
    "annotations of a signature": Case(
        "def helper(rate: 2.0 = 1.0): return rate", "float(inspect.signature(helper).parameters['rate'].annotation) * helper()",
        "helper.__annotations__.update(rate=5.0)"),
    "globals of a frame": Case("rate, key = 2.0, 'ra' + 'te'", "inspect.currentframe().f_globals[key]", "globals().update({key: 5.0})",
                               has_plan=False),
    "text of a namespace": Case(
        "space = types.SimpleNamespace(rates=[2.0])", "2.0 if '5.0' in str(space) else 3.0", "vars(space)['ra' + 'tes'].__setitem__(0, 5.0)"),
    "equal namespaces": Case(
        "space, other = types.SimpleNamespace(rates=[2.0]), types.SimpleNamespace(rates=[2.0])", "2.0 if space == other else 3.0",
        "vars(space)['ra' + 'tes'].__setitem__(0, 5.0)"),
    "class attribute of a base": Case(BASES, "thing.scale", "setattr(Middle, LATE, 5.0)"),
    "class property": Case(KIND, "thing.scale", "setattr(Kind, LATE, property(lambda self: 5.0))"),
    "class of an object": Case(KIND + "class Other(Kind):\n    scale = 5.0", "thing.scale", "setattr(thing, '__class__', Other)"),
    "class with other bases": Case(BASES + "class Other:\n    scale = 5.0", "thing.scale",
                                   "setattr(Middle, '__bases__', (Other,))", has_plan=True),
    "class with the metadata of a field": Case(
        "table = {'scale': 2.0}\n@dataclasses.dataclass\nclass Row:\n    rate: float = dataclasses.field(default=1.0, metadata=table)\n"
        "row = Row()", "row.__dataclass_fields__['rate'].metadata['scale']", "table.update(scale=5.0)"),
    "class with the metadata of its fields": Case(
        "table = {'scale': 2.0}\n@dataclasses.dataclass\nclass Row:\n    rate: float = dataclasses.field(default=1.0, metadata=table)\n"
        "row = Row()", "dataclasses.fields(row)[0].metadata['scale']", "table.update(scale=5.0)"),
    "class with the default of a field": Case(
        "row = Data()", "row.__dataclass_fields__['scale'].default", "setattr(Data.__dataclass_fields__['scale'], 'default', 5.0)"),
    "class with a dispatch": Case(
        "@functools.singledispatch\ndef rate_of(value):\n    return 2.0", "rate_of(config)",
        "rate_of.register(Config, lambda value: 5.0)"),
    "class with a dispatch of a method": Case(
        "class Kind:\n    @functools.singledispatchmethod\n    def rate(self, value):\n        return 2.0\nthing = Kind()",
        "thing.rate(config)", "Kind.__dict__['rate'].register(Config, lambda self, value: 5.0)"),
    "class of a module": Case(
        "settings = types.ModuleType('settings')\nclass Other(types.ModuleType):\n    rate = 5.0",
        "getattr(settings, 'rate', 2.0)", "setattr(settings, '__class__', Other)"),
    "class of a metaclass": Case("class Meta(type):\n    scale = 2.0\nclass Kind(metaclass=Meta):\n    pass", "Kind.scale",
                                 "setattr(Meta, LATE, 5.0)"),
    "class of the class of a model": Case(
        "class Meta(type):\n    scale = 2.0\nclass Own(BareNet, metaclass=Meta):\n    def forward(self, source):\n"
        "        return (source @ self.weight) * type(self).scale", "None", "setattr(Meta, LATE, 5.0)", "Own()"),
    "class that becomes a mapping": Case(TABLE, "choose()", "collections.abc.Mapping.register(Table)"),
    "class that becomes a sequence": Case(PAIR, "choose()", "collections.abc.Sequence.register(Pair)"),
    "class of a protocol": Case(
        KIND + "@typing.runtime_checkable\nclass HasRate(typing.Protocol):\n    def rate(self) -> float: ...",
        "2.0 if isinstance(thing, HasRate) else 3.0", "setattr(Kind, 'ra' + 'te', lambda self: 1.0)"),
    "class of an enum": Case("class Mode(enum.Enum):\n    FIRST = 2.0", "Mode.FIRST.value",
                             "setattr(Mode.FIRST, '_value_', 5.0)"),
    "silent register of a class": Case(
        "class Rated(abc.ABC):\n    pass", "2.0 if isinstance(config, Rated) else 3.0", "Rated.register(Config)"),
    "silent register of a class below": Case(
        "class Rated(abc.ABC):\n    pass\nclass Child(Rated):\n    pass", "2.0 if isinstance(config, Rated) else 3.0",
        "Child.register(Config)"),
    "silent register of a class in a pattern": Case(
        "class Rated(abc.ABC):\n    pass\ndef choose():\n    match config:\n        case Rated():\n            return 2.0\n"
        "    return 3.0", "choose()", "Rated.register(Config)"),
    "silent register with a cache token of Python": Case(
        "class Rated(abc.ABC):\n    pass\nget_token = abc.get_cache_token\nabc.get_cache_token = lambda: get_token()",
        "2.0 if isinstance(config, Rated) else 3.0", "Rated.register(Config)", has_plan=False,
        undo="setattr(abc, 'get_cache_token', get_token)"),
    "silent end of a memo of dicts": Case(
        "@functools.lru_cache\ndef recall(_key):\n    return {'scale': config.scale}\nrecall(0)\nconfig.scale = 5.0",
        "recall(0)['scale']", "recall.cache_clear()", has_plan=False),
    "silent end of a weak reference": Case(
        "class Holding(BareNet):\n    def __init__(self):\n        super().__init__()\n        self.register_buffer('rate', torch.tensor(2.0))\n"
        "        self.ref = weakref.ref(self.rate)\n    def forward(self, source):\n"
        "        return (source @ self.weight) * (5.0 if self.ref() is None else 2.0)",
        "None", "delattr(model, 'rate')", "Holding()", has_plan=False),
    "silent counts of a memo": Case(
        "@functools.cache\ndef recall(_key):\n    return 2.0\nrecall(0)", "float(recall.cache_info().hits + 1)", "recall(0)",
        has_plan=False),
    "silent end of a memo of many results": Case(
        "@functools.cache\ndef recall(_key):\n    return config.scale\nfor key in range(300): recall(key)\nconfig.scale = 5.0",
        "recall(0)", "recall.cache_clear()", has_plan=False),
    "silent name by torch": Case(ACTING.replace("type(self.act).__name__", "self.act._get_name()"), "None",
                                 "setattr(nn.ReLU, '__name__', 'Other')", "Acting()"),
    "silent name by a getter": Case(
        "NAME_OF = operator.attrgetter('__name__')", "2.0 if NAME_OF(type(config)) == 'Config' else 3.0",
        "setattr(Config, '__name__', 'Other')"),
    "silent name by a computed name": Case(
        "field = '__na' + 'me__'", "2.0 if getattr(type(config), field) == 'Config' else 3.0",
        "setattr(Config, '__name__', 'Other')"),
    "silent name of a class of torch": Case(ACTING, "None", "setattr(nn.ReLU, '__name__', 'Other')", "Acting()"),
    "silent name of a method": Case(
        "Config.rate = lambda self: 1.0\nname = Config.rate.__name__", "2.0 if config.rate.__name__ == name else 3.0",
        "setattr(Config.rate, '__name__', 'x')"),
    "silent name behind another __class__": Case(
        "def helper(): return 1.0\nclass Kind:\n    __class__ = property(lambda self: helper)\nthing, first = Kind(), 'helper'",
        "2.0 if thing.__class__.__name__ == first else 3.0", "setattr(helper, '__name__', 'other')"),
    "silent name in the text of an error": Case(
        "class Own(BareNet):\n    def forward(self, source):\n        try:\n            return self.absent\n        except AttributeError as error:\n"
        "            return (source @ self.weight) * len(str(error))",
        "None", "setattr(Own, '__name__', 'AnotherName')", "Own()"),
    "silent name of a class": Case("first = 'Config'", "2.0 if type(config).__name__ == first else 3.0",
                                   "setattr(Config, '__na' + 'me__', 'Other')"),
    "silent name of a nested class": Case("first = 'Config'", "2.0 if type(config).__qualname__ == first else 3.0",
                                          "setattr(Config, '__qualna' + 'me__', 'Other')"),
    "silent module of a function": Case(
        "def helper():\n    return 1.0\nfirst = helper.__module__", "2.0 if helper.__module__ == first else 3.0",
        "setattr(helper, '__module__', 'other')"),
    "silent text of a function": Case(
        "def helper():\n    '2.0'\n    return 1.0", "float(helper.__doc__) * helper()", "setattr(helper, '__do' + 'c__', '5.0')"),
    "silent name of a function": Case(
        "def helper():\n    return 1.0", "2.0 if helper.__name__ == 'helper' else 3.0", "setattr(helper, '__na' + 'me__', 'x')"),
    "silent end of a memo": Case(
        "@functools.lru_cache\ndef recall(_key):\n    return config.scale\nrecall(0)\nconfig.scale = 5.0", "recall(0)",
        "recall.cache_clear()"),
    "silent name of one of many functions": Case(
        HELD_FUNCTIONS, "2.0 if read.__name__ == '<lambda>' and STEPS else 3.0", "setattr(read, '__na' + 'me__', 'x')", has_plan=False),
    "silent name of one of many functions beside many ops": Case(
        HELD_FUNCTIONS + DEEP.replace("Kind", "STEPS"), "None", "setattr(read, '__na' + 'me__', 'x')", "Deep()"),
    # Such a model gets a walk of the code that ran, and a function that did not run and that nothing reads has no name there.
    "silent name of one of too many functions": Case(
        MANY_FUNCTIONS.replace("900", "4200") + DEEP, "None", "setattr(read, '__na' + 'me__', 'x')", "Deep()"),
    "memo that is full": Case(
        "@functools.lru_cache(maxsize=2)\ndef recall(_key):\n    return config.scale\nrecall(0), recall(1)", "recall(0)",
        "setattr(config, LATE, 5.0), recall(1), recall(2)", has_plan=False),
    "memo that gets full": Case(
        "@functools.lru_cache(maxsize=2)\ndef recall(_key):\n    return config.scale\nrecall(0)", "recall(0)",
        "recall(1), setattr(config, LATE, 5.0), recall(2)"),
    "memo of one entry": Case(
        "@functools.lru_cache(maxsize=1)\ndef recall(_key):\n    return config.scale\nrecall(0)", "recall(0)",
        "setattr(config, LATE, 5.0), recall(1)"),
    "silent end of a memo with no bound": Case(
        "@functools.cache\ndef recall(_key):\n    return config.scale\nrecall(0)\nconfig.scale = 5.0", "recall(0)",
        "recall.cache_clear()"),
    "silent write of a result of a traced call": Case(
        "@functools.lru_cache(maxsize=None)\ndef load(name):\n    return [2.0]\ncalls = []\n"
        "def clear(*_):\n    calls.append(0)\n    if len(calls) in (8, 16): load.cache_clear()\n"
        "def make(read):\n    model = BareNet(read)\n    model.register_forward_pre_hook(clear)\n    return model",
        "load('a')[0]", "load('a').__setitem__(0, 5.0)", "make(read)", has_plan=False),
    "silent write of a list in a memo": Case(
        "@functools.lru_cache\ndef recall(_key):\n    return [config.scale]\nrecall(0)", "recall(0)[0]",
        "recall(0).__setitem__(0, 5.0)", has_plan=False),
    "silent write of a list in a memo with no bound": Case(
        "@functools.cache\ndef recall(_key):\n    return [config.scale]\nrecall(0)", "recall(0)[0]",
        "recall(0).__setitem__(0, 5.0)", has_plan=False),
    "logger with a number": Case(LOGGER + "log.scale = 2.0", "log.scale", "setattr(log, LATE, 5.0)"),
    "logger with a list": Case(LOGGER + "log.rates = [2.0]", "log.rates[0]", "vars(log)['ra' + 'tes'].__setitem__(0, 5.0)"),
    "logger with an object": Case(LOGGER + "log.config = Config()", "log.config.scale", "setattr(log.config, LATE, 5.0)"),
    "logger with a late name": Case(LOGGER, "2.0 * getattr(log, 'scale', 1.0)", "setattr(log, LATE, 5.0)"),
    "logger with a name that the forward computes": Case(
        LOGGER + "log.scale, part = [2.0], 'ale'", "getattr(log, f'sc{part}')[0]", "vars(log)[LATE].__setitem__(0, 5.0)"),
    "logger with a key that the forward computes": Case(
        LOGGER + "log.scale, key = [2.0], LATE", "vars(log)[key][0]", "vars(log)[LATE].__setitem__(0, 5.0)"),
    "logger on a layer": Case(
        LOGGER + OWN.replace("{read}", "self.log.scale") + "log.scale = 2.0\ndef make():\n    model = Own()\n    model.log = log\n    return model",
        "None", "setattr(log, LATE, 5.0)", "make()"),
    "logger of a class of the program": Case(
        "import logging\nclass Kept(logging.Logger):\n    def __init__(self, name):\n        super().__init__(name)\n        self.scale = 2.0\n"
        "log = Kept('kept')", "log.scale", "setattr(log, LATE, 5.0)"),
    "logger with another tensor": Case(
        LOGGER + "log.table = torch.full((8,), 2.0)", "log.table", "setattr(log, 'ta' + 'ble', torch.full((8,), 5.0))", has_plan=False),
    "logger with a tensor that gets other data": Case(
        LOGGER + "log.table = torch.full((8,), 2.0)", "log.table", "setattr(log.table, 'data', torch.full((8,), 5.0))",
        has_plan=False),
    "logger with a buffer that becomes another tensor": Case(
        LOGGER + SHARED.format(alias=""), "None", "setattr(log, 'ta' + 'ble', torch.full((8,), 5.0))", "make()"),
    "logger with an alias of a buffer that becomes another tensor": Case(
        LOGGER + SHARED.format(alias=".view(8)"), "None", "setattr(log, 'ta' + 'ble', torch.full((8,), 5.0))", "make()"),
    "logger with an own __dict__": Case(
        "import logging\nclass Kept(logging.Logger):\n    __dict__ = property(lambda self: {})\nlog = Kept('kept')\nlog.scale = 2.0",
        "log.scale", "setattr(log, LATE, 5.0)", has_plan=False),
    "logger whose level the forward reads": Case(
        LOGGER + "log.setLevel(logging.INFO)", "2.0 if log.level == logging.INFO else 3.0", "log.setLevel(logging.DEBUG)"),
    "logger that the forward writes": Case(
        LOGGER + "log.count = 0\ndef load():\n    log.count += 1\n    return config.scale", "load()", "setattr(config, LATE, 5.0)",
        has_plan=False),
    "logger that the forward calls": Case(
        LOGGER + "log.scale = 2.0\ndef load():\n    log.debug('a call')\n    return log.scale", "load()", "setattr(log, LATE, 5.0)"),
    "alias of a buffer that gets other data": Case(
        ALIASED, "PLACES.alias", "setattr(PLACES.alias, 'data', torch.full((8,), 5.0))", "Aliased(read)"),
    "alias of a buffer that gets another storage": Case(
        ALIASED, "PLACES.alias", "PLACES.alias.set_(torch.full((8,), 5.0))", "Aliased(read)"),
    "alias of a buffer that is written in place": Case(ALIASED, "PLACES.alias", "PLACES.alias.mul_(2.5)", "Aliased(read)"),
    "alias of a buffer beside a write of the buffer": Case(ALIASED, "PLACES.alias", "model.table.fill_(5.0)", "Aliased(read)"),
    "alias of a buffer that moves away": Case(
        ALIASED, "PLACES.alias", "setattr(model.table, 'data', torch.full((8,), 5.0)), PLACES.alias.mul_(1.5)", "Aliased(read)"),
    "alias of a buffer in a dict that gets other data": Case(
        ALIASED, "TABLE['alias']", "setattr(TABLE['alias'], 'data', torch.full((8,), 5.0))", "Aliased(read)"),
    "alias of a buffer on a logger that gets other data": Case(
        LOGGER + SHARED.format(alias=".view(8)"), "None", "setattr(log.table, 'data', torch.full((8,), 5.0))", "make()"),
    "alias of a buffer on the layer that gets other data": Case(
        ALIASED, "model.alias", "setattr(model.alias, 'data', torch.full((8,), 5.0))", "Aliased(read)"),
    "alias of a weight that gets other data": Case(
        ALIASED, "PLACES.other.sum()", "setattr(PLACES.other, 'data', torch.full((8, 8), 5.0))", "Aliased(read)"),
    "data of a number": Case("", "torch.tensor(config.scale)", "setattr(config, LATE, 5.0)"),
    "data of a list": Case("rows = [2.0]", "torch.tensor(rows)", "rows.__setitem__(0, 5.0)"),
    "data of a list in a tuple": Case("rows = [2.0]", "torch.tensor((rows, [3.0]))[0]", "rows.__setitem__(0, 5.0)"),
    "data of a method": Case("rows = [2.0]", "model.weight.new_tensor(rows)", "rows.__setitem__(0, 5.0)"),
    "data by a keyword": Case("rows = [2.0]", "torch.tensor(dtype=torch.float32, data=rows)", "rows.__setitem__(0, 5.0)"),
    "data of an index": Case("rows = [1]", "torch.arange(4.0).index_select(0, torch.tensor(rows))", "rows.__setitem__(0, 3)"),
    "data of a list in a config": of_list("torch.tensor(config.rates)"),
    "data that a loop makes": Case(
        "rows = [2.0]", "torch.tensor([rate * 2.0 for rate in rows])", "rows.__setitem__(0, 5.0)"),
    "data of an array": Case(
        "import array\nrows = array.array('f', [2.0])", "torch.tensor(rows)", "rows.__setitem__(0, 5.0)", has_plan=False),
    "data of a view of bytes": Case(
        "rows = bytearray([2])", "torch.tensor(memoryview(rows)).float()", "rows.__setitem__(0, 5)", has_plan=False),
    "data of an array of numpy": Case(
        "rows = np.array([2.0], dtype=np.float32)", "torch.tensor(rows)", "rows.__setitem__(0, 5.0)", has_plan=False),
    "data of an object with items": Case(
        "class Rows:\n    def __len__(self): return 1\n    def __getitem__(self, place):\n        if place: raise IndexError\n"
        "        return config.scale\nrows = Rows()", "torch.tensor(rows)", "setattr(config, LATE, 5.0)", has_plan=False),
    "data that holds a tensor": Case(
        "", "torch.tensor([model.weight.sum() * 0.0 + config.scale])", "setattr(config, LATE, 5.0)", has_plan=False),
    "data of a method that holds a tensor": Case(
        "", "model.weight.new_tensor([model.weight.sum() * 0.0 + config.scale])", "setattr(config, LATE, 5.0)", has_plan=False),
    "data of a method in a local list that holds a tensor": Case(
        "def load():\n    rows = [(model.weight.sum() * 0.0 + config.scale,)]\n    return model.weight.new_tensor(rows)", "load()",
        "setattr(config, LATE, 5.0)", has_plan=False),
    "data after a keyword that holds a tensor": Case(
        "", "torch.tensor(dtype=torch.float32, data=[model.weight.sum() * 0.0 + config.scale])", "setattr(config, LATE, 5.0)",
        has_plan=False),
    "data that holds a tensor and that detach_ ends": Case(
        "", "torch.as_tensor([model.weight.sum() * 0.0 + config.scale]).detach_()", "setattr(config, LATE, 5.0)", has_plan=False),
    "data for the method of the class": Case(
        "rows = [2.0]\ndef load():\n    weight = model.weight\n    return torch.Tensor.new_tensor(weight, rows)", "load()",
        "rows.__setitem__(0, 5.0)"),
    "data that is a tensor": Case(
        "", "model.weight.new_tensor(model.weight.sum() * 0.0 + config.scale)", "setattr(config, LATE, 5.0)"),
    "data through a partial": Case(
        "rows = [2.0]\nmake = functools.partial(torch.tensor, rows)", "make()", "rows.__setitem__(0, 5.0)", has_plan=False),
    "data through map": Case(
        "import array\nrows = array.array('f', [2.0])", "next(map(torch.tensor, [rows]))", "rows.__setitem__(0, 5.0)",
        has_plan=False),
    "data through a methodcaller": Case(
        "import array\nrows = array.array('f', [2.0])\nmake = operator.methodcaller('new_tensor', rows)", "make(model.weight)",
        "rows.__setitem__(0, 5.0)", has_plan=False),
    "data of a methodcaller that holds a tensor": Case(
        "kept = torch.tensor(2.0)\nmake = operator.methodcaller('new_tensor', (kept,))", "next(map(make, [model.weight]))",
        "kept.fill_(5.0)", has_plan=False),
    # The setter of _grad_fn calls detach_ on a tensor that Tensor.new gave, and no judge looked at that data.
    "data that the setter of a gradient ends": Case(
        "kept = torch.tensor(2.0)\ndef load():\n    made = model.weight.new((kept,))\n    made._grad_fn = None\n    return made",
        "load()", "kept.fill_(5.0)", has_plan=False),
    "data that the setter of a gradient ends by a computed name": Case(
        "kept, part = torch.tensor(2.0), '_grad'\ndef load():\n    made = model.weight.new((kept,))\n"
        "    setattr(made, part + '_fn', None)\n    return made", "load()", "kept.fill_(5.0)", has_plan=False),
    "data that is a tensor for as_tensor in a map": Case(
        "", "next(map(torch.as_tensor, [model.weight.sum()])) * 0.0 + config.scale", "setattr(config, LATE, 5.0)"),
    "data that is a tensor for a partial of as_tensor": Case(
        "", "functools.partial(torch.as_tensor, dtype=torch.float32)(model.weight.sum()) * 0.0 + config.scale",
        "setattr(config, LATE, 5.0)"),
    "data that is a tensor for as_tensor in a tree": Case(
        "from torch.utils import _pytree", "_pytree.tree_map(torch.as_tensor, (model.weight.sum(),))[0] * 0.0 + config.scale",
        "setattr(config, LATE, 5.0)"),
    "data of an array that detach_ ends": Case(
        "import array\nrows = array.array('f', [2.0])", "torch.as_tensor(rows).detach_()", "rows.__setitem__(0, 5.0)",
        has_plan=False),
    "data of an array in a class of tensors": Case(
        "import array\nrows = array.array('f', [2.0])", "torch.FloatTensor(rows).detach_()", "rows.__setitem__(0, 5.0)",
        has_plan=False),
    "data of an array for the class of a tensor": Case(
        "import array\nrows = array.array('f', [2.0])", "torch.Tensor(rows).detach_()", "rows.__setitem__(0, 5.0)",
        has_plan=False),
    "data of an array in a new tensor": Case(
        "import array\nrows = array.array('f', [2.0])", "model.weight.new(rows).detach_()", "rows.__setitem__(0, 5.0)",
        has_plan=False),
    # A type variable has no __dict__, so no watch sees that the forward keeps the tensor there.
    "data that the program writes later": Case(
        "HELD = typing.TypeVar('HELD')\ndef load():\n    HELD.made = torch.tensor([2.0])\n    return HELD.made",
        "load()", "HELD.made.mul_(2.5)"),
    "data that the program moves later": Case(
        "HELD = typing.TypeVar('HELD')\ndef load():\n    HELD.made = torch.tensor([2.0])\n    return HELD.made",
        "load()", "HELD.made.set_(torch.tensor([5.0]))"),
    "data that the forward keeps on a logger": Case(
        "import logging\nlog = logging.getLogger('data')\ndef load():\n    log.made = torch.tensor([2.0])\n    return log.made",
        "load()", "log.made.mul_(2.5)", has_plan=False),
    "context that the forward sets": Case(CONTEXT, "run(lambda: RATE.get())", "setattr(config, LATE, 5.0)"),
    "context that the forward sets to a list": Case(
        CONTEXT + "config.scale = [2.0]", "run(lambda: RATE.get()[0])", "config.scale.__setitem__(0, 5.0)"),
    "context with a value of the program that the forward sets": Case(
        CONTEXT + "RATE.set(7.0)", "run(lambda: RATE.get())", "setattr(config, LATE, 5.0)"),
    "context that the forward sets two times": Case(
        CONTEXT, "run(lambda: run(lambda: RATE.get()) * RATE.get())", "setattr(config, LATE, 5.0)"),
    "context after its reset": Case(CONTEXT + "RATE.set(2.0)", "run(lambda: 1.0) * RATE.get()", "RATE.set(5.0)", has_plan=False),
    "context before its set": Case(CONTEXT + "RATE.set(2.0)", "RATE.get() * run(lambda: 1.0)", "RATE.set(5.0)", has_plan=False),
    "context with a default": Case(CONTEXT, "RATE.get(2.0) * run(lambda: 1.0)", "RATE.set(5.0)", has_plan=False),
    "context of another variable": Case(
        CONTEXT + "OTHER = contextvars.ContextVar('other')\nOTHER.set(2.0)", "run(lambda: OTHER.get())", "OTHER.set(5.0)", has_plan=False),
    "context that the forward leaves": Case(
        CONTEXT + "def leave():\n    RATE.set(config.scale)\n    return 2.0", "leave()", "setattr(config, LATE, 5.0)", has_plan=False),
    "context that the forward sets to the value from before": Case(
        CONTEXT + "RATE.set(config.scale)", "run(lambda: 2.0) * config.scale", "setattr(config, LATE, 5.0)"),
    "context that gives the value from before": Case(
        CONTEXT + "RATE.set(config.scale)", "run(lambda: RATE.get())", "setattr(config, LATE, 5.0)", has_plan=False),
    "context by the old value of a token": Case(
        CONTEXT + "RATE.set(2.0)\ndef load():\n    token = RATE.set(1.0)\n    try: return token.old_value\n    finally: RATE.reset(token)",
        "load()", "RATE.set(5.0)", has_plan=False),
    "context by a getter of the old value": Case(
        CONTEXT + "RATE.set(2.0)\nOLD = operator.attrgetter('old_value')\ndef load():\n    token = RATE.set(1.0)\n"
        "    try: return OLD(token)\n    finally: RATE.reset(token)", "load()", "RATE.set(5.0)", has_plan=False),
    "context in a map": Case(CONTEXT + "RATE.set(2.0)", "next(map(RATE.get, [1.0]))", "RATE.set(5.0)", has_plan=False),
    "context of a copy": Case(CONTEXT + "RATE.set(2.0)", "contextvars.copy_context()[RATE]", "RATE.set(5.0)", has_plan=False),
    "context by a stored get": Case(CONTEXT + "RATE.set(2.0)\nask = RATE.get", "ask()", "RATE.set(5.0)", has_plan=False),
    "import in a branch that does not run": Case(
        "def load():\n    if config.other > 5.0:\n        import a_module_that_nobody_has\n    return config.scale", "load()",
        "setattr(config, LATE, 5.0)"),
    "import that fails": Case(
        "import sys\ndef load():\n    try:\n        import a_module_that_comes_late\n        return 5.0\n    except ImportError:\n        return 2.0",
        "load()", "sys.modules.update(a_module_that_comes_late=types.ModuleType('a_module_that_comes_late'))", has_plan=False),
    "import that a later branch runs": Case(
        "import sys\ndef load():\n    if config.other > 5.0:\n        import a_module_of_a_branch\n        return a_module_of_a_branch.rate\n"
        "    return 2.0", "load()",
        "sys.modules.update(a_module_of_a_branch=types.SimpleNamespace(rate=5.0)), setattr(config, 'oth' + 'er', 9.0)"),
    "dict that is another one": Case("", "config.scale", "setattr(config, '__dict__', {'scale': 5.0, 'other': 1.0})"),
    "dict that is cleared": Case("", "config.scale", "vars(config).clear(), vars(config).update(Config(5.0).__dict__)"),
    "dict that grows": Case("", "config.scale", "vars(config).update({f'name{index}': index for index in range(200)}), "
                                                "setattr(config, LATE, 5.0)"),
    "dict with no name any more": Case(KIND + "Kind.scale, thing.scale = 5.0, 2.0", "thing.scale", "delattr(thing, LATE)"),
    "dict key of a class of texts": Case("class Name(str):\n    __hash__ = str.__hash__", "config.scale",
                                         "vars(config).update({Name(LATE): 5.0})"),
    "dict key that equals the text": Case(
        "class Key:\n    def __hash__(self): return hash(LATE)\n    def __eq__(self, other): return other == LATE",
        "config.scale", "vars(config).update({Key(): 5.0})"),
    "dict of a builtin": Case("", "float(max(1.0, 2.0))", "globals().update(max=lambda *_: 5.0)"),
    "dict of the modules": Case(
        "import sys\nfirst, second = (types.ModuleType('late_settings') for _ in range(2))\n"
        "first.scale, second.scale = 2.0, 5.0\nsys.modules['late_settings'] = first\n"
        "def choose():\n    import late_settings\n    return late_settings.scale", "choose()",
        "sys.modules.update(late_settings=second)"),
    "dict of a memo": Case("@functools.cached_property\ndef double(self):\n    return self.scale * 2.0\nConfig.double = double\n"
                           "double.__set_name__(Config, 'double')\nconfig.double",
                           "config.double", "vars(config).update({LATE: 5.0}), delattr(config, 'double')"),
    "model with the name of a layer": in_model("getattr(self.config, 'encoder.scale', 2.0)",
                                               "setattr(config, 'encoder.scale', 5.0)"),
    "model with super()": Case(SUB, "None", "setattr(Base, 'gain_' + 'first', 5.0)", "Sub()"),
    "model with a computed name": in_model("getattr(self, f'gain_{self.stage}')", "setattr(Own, 'gain_' + 'first', 5.0)"),
    "model with a buffer": in_model("self.scale", "model.register_buffer(LATE, torch.tensor(5.0))"),
    "model with a getter": Case(OWN.replace("{read}", "GETTER(self)") + "GETTER = operator.attrgetter('config.scale')", "None",
                                "setattr(config, LATE, 5.0)", "Own()"),
    "model with a function of autograd": Case(
        FUNCTION + OWN.replace("(source @ self.weight) * {read}", "Double.apply(source @ self.weight)"), "None",
        "setattr(Double, 'forward', staticmethod(lambda ctx, source: source * 5.0))", "Own()", has_plan=False),
    "model with an op of Python": Case(
        OPERATOR + "def scale_by_config(source): return source * config.scale\n"
        "LIBRARY.impl('scaled', scale_by_config, 'CPU')", "None", "setattr(config, LATE, 5.0)", "Scaled()", has_plan=False),
    "model with an op of Python that it knows": Case(
        OPERATOR.replace("(source @ self.weight)", "(source @ self.weight * bool(scale_by_config))")
        + "def scale_by_config(source): return source * config.scale\n"
        "LIBRARY.impl('scaled', scale_by_config, 'CPU')", "None", "setattr(config, LATE, 5.0)", "Scaled()"),
    "model with an op of Python that computes a name": Case(
        OPERATOR + "part = 'ale'\ndef scale_by_config(source): return source * getattr(config, f'sc{part}')\n"
        "LIBRARY.impl('scaled', scale_by_config, 'CPU')", "None", "setattr(config, LATE, 5.0)", "Scaled()", has_plan=False),
    "model with a guard": Case(
        "class Guard:\n    def __enter__(self): return config.scale\n    def __exit__(self, *_): return None\n"
        "def choose():\n    with Guard() as scale:\n        return scale", "choose()", "setattr(config, LATE, 5.0)"),
    "model with a guard of C": Case(
        "class Guard:\n    __enter__ = functools.partial(getattr, config, LATE)\n"
        "    def __exit__(self, *_): return None\nguard = Guard()\n"
        "def choose():\n    with guard as scale:\n        return scale", "choose()", "setattr(config, LATE, 5.0)"),
}


def make_space(case: Case) -> dict[str, Any]:
    """The names of the program of a case: its model, and its write as the function change."""
    # A dataclass looks its module up by the name.
    module = sys.modules[MODULE] = types.ModuleType(MODULE)
    space: dict[str, Any] = vars(module)
    source = f"{PRELUDE}\n{case.setup}\ndef read():\n    return {case.read}\nmodel = {case.model}\n"
    # The program has its own flags, so its annotations are no texts as the ones of this file.
    exec(compile(source, f"{MODULE}.py", "exec", dont_inherit=True), space)
    # The write is code of another file, so the forward holds none of its names.
    exec(compile(f"def change():\n    {case.change}\ndef undo():\n    {case.undo}\n", "late_writes_of_a_loop.py", "exec"), space)
    return space


def judge_first_plan() -> list[str]:
    """Look at the tries before the first replay of three layers and of a model that computes a name.

    Code of torch computes a name for a dropout, in a module of C, and the names
    of the parameters for a weight norm.  No plan waits for another walk by that,
    and none by a computed name with a number.  The session counts each try that
    asks for another walk by its reason.  The number of the call is no such count,
    because the background thread gives the region in its own time.
    """
    problems = []
    space = make_space(Case("config.rate_warm, part = 2.0, 'warm'", "getattr(config, f'rate_{part}')", "None"))
    for layer in (torch.nn.Identity(), torch.nn.Dropout(),
                  torch.nn.utils.parametrizations.weight_norm(torch.nn.Linear(WIDTH, WIDTH)), space["model"]):
        model = layer if layer is space["model"] else torch.nn.Sequential(torch.nn.Linear(WIDTH, WIDTH), layer).eval()
        with CrucibleNative() as ctx, torch.no_grad():
            ctx.enable_region_replay(model)
            calls = 0
            while not ctx.replay_outcomes[ReplayOutcome.DONE] and calls < CALLS_BEFORE:
                model(torch.rand(4, WIDTH))
                ctx.flush()
                calls += 1
            if not ctx.replay_outcomes[ReplayOutcome.DONE] or not OTHER_WALKS.isdisjoint(ctx.replay_refusals):
                problems.append(f"{model} has {ctx.replay_outcomes[ReplayOutcome.DONE]} replays after {calls} calls, and its tries "
                                f"end with {dict(ctx.replay_refusals)}")
    # A dropout replays also when the trace of another thread has the place of getattr, so that no recorder runs.
    other = NameRecorder()
    other.install()
    try:
        model = torch.nn.Sequential(torch.nn.Linear(WIDTH, WIDTH), torch.nn.Dropout()).eval()
        with CrucibleNative() as ctx, torch.no_grad():
            ctx.enable_region_replay(model)
            for _ in range(CALLS_BEFORE):
                model(torch.rand(4, WIDTH))
                ctx.flush()
            replays = ctx.replay_outcomes[ReplayOutcome.DONE]
    finally:
        other.remove()
    return problems + ([] if replays else ["a dropout gets no plan beside another recorder"])


def judge_garbage() -> list[str]:
    """End the plan of a model again and again, and look that no prepare leaves an object for the garbage collector.

    A collection stops the forward for some milliseconds, and it comes the
    sooner the more objects wait for one.
    """
    model = torch.nn.Sequential(torch.nn.Linear(WIDTH, WIDTH))
    model.register_buffer("rate", torch.ones(1))
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        for _ in range(CALLS_BEFORE):
            model(torch.rand(4, WIDTH))
            ctx.flush()
        gc.collect()
        gc.disable()
        try:
            for _ in range(10):
                model.rate = torch.ones(1)
                for _ in range(8):
                    model(torch.rand(4, WIDTH))
                ctx.flush()
            found = gc.collect()
        finally:
            gc.enable()
    return [f"ten prepares leave {found} objects for the garbage collector"] if found else []


RUNS = logging.getLogger("runs of Failing")


class Failing(torch.nn.Module):
    """A net that computes a name, reads a list and a memo, and can raise an error."""

    def __init__(self) -> None:
        """Make the layer, the list and the memo."""
        super().__init__()
        self.lin, self.rates, self.part, self.fails = torch.nn.Linear(WIDTH, WIDTH), [2.0], "rate", False
        self.recall = functools.lru_cache(lambda place: float(place))

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Run the layer times some numbers, or raise the error of the program."""
        # The walk leaves the fields of logging itself out, so the forward can count its runs in one.
        RUNS.handlers.append(logging.NullHandler())
        if self.fails:
            raise KeyError("the error of the program")
        return self.lin(source) * getattr(self, f"{self.part}s")[0] * self.recall(3)


STEPS = ((ReplayPins, ("__init__", "holds_any", "learn", "refusal_of", "misses_names", "misses_namespaces", "has_foreign_hooks",
                       "hold_library_names", "pinned_state")),
         (ForwardTrace, ("__init__", "__enter__", "end", "program_codes", "_judge_call", "_look_at_codes")),
         (NameRecorder, ("__init__", "install", "remove")), (_DispatchLib, ("replay_prepare",)))


def as_step(function: Any) -> Any:
    """Give a function the file name of the session, because an error is one of the session only when no frame runs code of
    the program."""
    function.__code__ = function.__code__.replace(co_filename=sys.modules[ReplayPins.__module__].__file__)
    return function


def judge_step(owner: type, name: str, fails: bool) -> list[str]:
    """Let one step of a verify raise an error one time in each call, and look at the results and at what stays."""
    model, original, wrong, calls = Failing(), vars(owner)[name], [], [0]
    step = original.__func__ if isinstance(original, staticmethod) else original

    @as_step
    def fail(*args: Any, **options: Any) -> Any:
        """Raise an error at the first call of the step, and run it at the others."""
        calls[0] += 1
        if calls[0] == 1:
            raise TypeError("the error of the step")
        return step(*args, **options)

    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        for call in range(CALLS_BEFORE):
            calls[0], source = 0, torch.rand(4, WIDTH)
            is_failing = 2 <= call < 8
            if fails and call in (2, 8):
                model.fails = is_failing
            setattr(owner, name, (staticmethod(fail) if step is not original else fail) if is_failing else original)
            RUNS.handlers.clear()
            try:
                result = model(source)
                if len(RUNS.handlers) > 1:
                    wrong.append(f"the forward runs {len(RUNS.handlers)} times in the call {call}")
                expected = "an error" if model.fails else Failing.forward(model, source)
                is_right = not model.fails and torch.equal(result, expected)
            except KeyError:
                is_right = model.fails and len(RUNS.handlers) == 1
            except TypeError as error:
                is_right = False
                wrong.append(f"the call raises {error!r}")
            finally:
                setattr(owner, name, original)
            wrong += [] if is_right else [f"the call {call} is wrong"]
            ctx.flush()
        replays = ctx.replay_outcomes[ReplayOutcome.DONE]
    if type(getattr) is not types.BuiltinFunctionType:
        wrong.append("the recorder stays in the builtins")
    return wrong + ([] if replays else ["no call replays after the errors"])


def judge_steps() -> list[str]:
    """Let each step of a verify fail, with a forward that gives a result and with one that raises an error."""
    problems = [f"{owner.__name__}.{name}, {'an error' if fails else 'a result'}: {problem}" for owner, names in STEPS
                for name in names for fails in (False, True) for problem in judge_step(owner, name, fails)[:2]]
    return problems


class Late(Exception):
    """An error that the program raises at any line of a call."""


class LateHandler:
    """An object that handles a signal, and raises an error of the interpreter in code of the program."""

    def __call__(self, *_: Any) -> None:
        """Raise the error."""
        raise TypeError("the error of the handler")


def raise_late(*_: Any) -> None:
    """The handler of a signal of the program, which raises an error of its own."""
    raise Late


@as_step
def send_late(kind: str) -> None:
    """Let an error of the program come at the next line of this thread, on one of its ways."""
    if kind == "another thread":
        ctypes.pythonapi.PyThreadState_SetAsyncExc(ctypes.c_ulong(threading.get_ident()), ctypes.py_object(Late))
        return
    # A handler of a library can raise an error of the interpreter, as the one of torch.utils.data does.  This one asks
    # for the length of the number of the signal.
    handler = {"handler": raise_late, "object": LateHandler(), "handler of a library": statistics.correlation,
               "partial": functools.partial(statistics.correlation, method="linear")}
    signal.signal(signal.SIGUSR1, handler[kind])
    os.kill(os.getpid(), signal.SIGUSR1)


def judge_late_errors() -> list[str]:
    """Let an error of the program come inside of some steps, before, in the place of and after an error of the forward.
    Each one must come out of the call, and the one of the forward stays its context."""
    problems, before = [], signal.getsignal(signal.SIGUSR1)
    for (owner, names), kind, fails in itertools.product(
            STEPS, ("another thread", "handler", "object", "handler of a library", "partial"), (False, True)):
        if fails and owner is _DispatchLib:
            # The forward raises before the prepare.
            continue
        name = {ForwardTrace: "end", NameRecorder: "remove"}.get(owner, names[0])
        original, model, came = vars(owner)[name], Failing(), []

        @as_step
        def send(*args: Any, _step: Any = original, _kind: str = kind, **options: Any) -> Any:
            """Run the step, and then let the error come."""
            setattr(owner, name, _step)
            found = _step(*args, **options)
            send_late(_kind)
            return found

        with CrucibleNative() as ctx, torch.no_grad():
            ctx.enable_region_replay(model)
            # The first verify finds that the handler reads a table of logging, and the second one prepares.
            for call in range(4):
                if call == 3:
                    model.fails = fails
                    setattr(owner, name, send)
                try:
                    model(torch.rand(4, WIDTH))
                except (Late, TypeError, KeyError) as error:
                    came.append(error)
                ctx.flush()
        setattr(owner, name, original)
        is_after = fails and owner in (ForwardTrace, NameRecorder)
        if len(came) != 1 or type(came[0]) is KeyError or (is_after and type(came[0].__context__) is not KeyError):
            problems.append(f"{owner.__name__}.{name}, {kind}, {'an error' if fails else 'a result'}: the call gives {came!r}")
    signal.signal(signal.SIGUSR1, before)
    return problems


def _names_in(state: tuple[tuple[Any, ...], ...]) -> list[tuple[Any, Any]]:
    """The references of a pinned state that are neither the content of a closure cell nor the __dict__ of a function, each as
    its name and its holder."""
    return [(name, holder) for name, holder in zip(state[4][::3], state[4][1::3], strict=True)
            if type(holder) is not types.CellType and name is not _DICT_FIELD]


def judge_unread_list() -> list[str]:
    """Let another method of the model grow a list that the forward does not read, and look what the plan compares."""
    case = in_model("config.scale", "model.count()")
    count = "    def count(self):\n        self.history.append(1.0)\n    def forward(self, source):"
    space = make_space(case._replace(setup=case.setup.replace("    def forward(self, source):", count)))
    model, states = space["model"], []
    model.history = []
    make_state = ReplayPins.pinned_state

    def keep_state(pins: ReplayPins) -> tuple[Any, ...]:
        """Keep the state that a prepare gets."""
        states.append(make_state(pins))
        return states[-1]

    ReplayPins.pinned_state = keep_state
    try:
        with CrucibleNative() as ctx, torch.no_grad():
            ctx.enable_region_replay(model)
            for call in range(CALLS_BEFORE + CALLS_AFTER):
                if call == CALLS_BEFORE:
                    before = ctx.replay_outcomes[ReplayOutcome.DONE]
                space["change"]()
                model(torch.rand(4, WIDTH))
                ctx.flush()
            replays = ctx.replay_outcomes[ReplayOutcome.DONE] - before
    finally:
        ReplayPins.pinned_state = make_state
    problems = [] if replays == CALLS_AFTER else [f"{replays} of {CALLS_AFTER} calls replay beside a list that nobody reads"]
    # The walk itself must stop at the bound, because it looks at the lists that nobody reads too.
    if _lists_in([1.0] * (_MOST_ITEMS + 1)) is not None or _lists_in([1.0] * _MOST_ITEMS) is None:
        problems.append("the walk takes another count of items")
    # The references of a usual plan are the content of cells and the __dict__ of functions alone.
    is_usual = states and states[-1][-2:] == ((), ()) and not _names_in(states[-1])
    return problems + ([] if is_usual else ["a usual plan has a probe, a name or a list"])


def judge_titles() -> list[str]:
    """Look that no title stands two times in CASES, because the second case would take the place of the first one."""
    tables = [node.value for node in ast.parse(Path(__file__).read_text()).body
              if isinstance(node, ast.AnnAssign) and ast.unparse(node.target) == "CASES"]
    titles = [ast.literal_eval(key) for table in tables for key in table.keys if key is not None]
    problems = [] if len(titles) > 300 else [f"the table has {len(titles)} titles"]
    return problems + [f"the title {title!r} stands two times" for title in sorted(set(titles)) if titles.count(title) > 1]


def judge_alias_of_argument() -> list[str]:
    """Pass views of a tensor that the program holds and writes, and then other tensors.  The forward reads the held tensor
    too, so no call of the second kind may read its argument there."""
    space = make_space(Case(
        "PLACES = types.SimpleNamespace(kept=torch.rand(4, 8))\nclass Reading(BareNet):\n    def forward(self, source):\n"
        "        return (source @ self.weight) * PLACES.kept", "None", "None", "Reading()"))
    model, kept, wrong = space["model"], space["PLACES"].kept, []
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model, ReplayFollow(every=1_000_000))
        for call in range(CALLS_BEFORE + CALLS_AFTER):
            source = kept.mul_(0.99).view(4, WIDTH) if call < CALLS_BEFORE else torch.rand(4, WIDTH)
            result = model(source)
            ctx.flush()
            with ctx.unrecorded():
                wrong += [] if torch.equal(result, type(model).forward(model, source)) else [call]
    return [f"the calls {wrong} are wrong"] if wrong else []


# A forward that makes tensors from lists of one length.  Each one ends before an ordinary tensor of its size comes, so the
# allocator gives the address of the one to the other.  {note} keeps the addresses in the twin of the forward.
ENDED_DATA = """
FIRST, SECOND, THIRD, ADDRESSES = [2.0] * 64, [3.0] * 64, [0.5] * 64, []
class Ending(BareNet):
    def forward(self, source):
        total = (source @ self.weight).sum()
        for rows in (FIRST, SECOND, FIRST, THIRD, SECOND):
            made = torch.tensor(rows)
            {note_made}
            total = total * made
            del made
            plain = total + 1.0
            {note_plain}
            total = total - plain * 0.5
            del plain
        return total
"""


def judge_ended_data() -> list[str]:
    """Make tensors from data that end inside of the forward, and give their addresses to ordinary tensors and to the next
    ones from data.  Each call must have the numbers of its own lists, also after a write of one list."""
    space = make_space(Case(ENDED_DATA.format(note_made="pass", note_plain="pass"), "None", "None", "Ending()"))
    twin = make_space(Case(ENDED_DATA.format(note_made="ADDRESSES.append(made.data_ptr())",
                                             note_plain="ADDRESSES.append(plain.data_ptr())"), "None", "None", "Ending()"))
    model, wrong, replays = space["model"], [], []
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model, ReplayFollow(every=1_000_000))
        for call in range(3 * CALLS_BEFORE):
            if call % CALLS_BEFORE == 0:
                space["FIRST"][call // CALLS_BEFORE] = 7.0
                replays.append(ctx.replay_outcomes[ReplayOutcome.DONE])
            source = torch.rand(4, WIDTH)
            result = model(source)
            ctx.flush()
            with ctx.unrecorded():
                wrong += [] if torch.equal(result, type(model).forward(model, source)) else [call]
                twin["model"](source)
        replays.append(ctx.replay_outcomes[ReplayOutcome.DONE])
    problems = [f"the calls {wrong} are wrong"] if wrong else []
    if any(before == after for before, after in itertools.pairwise(replays)):
        problems.append(f"no plan answers the calls after a write: {replays}")
    addresses = twin["ADDRESSES"]
    return problems if len(set(addresses)) < len(addresses) else [*problems, "no address came back"]


def judge_end_that_calls() -> list[str]:
    """Let the end of a tensor from data call another wrapped model, whose verify starts a watch of its own.  A forward that
    raises leaves its tensors to the next watch."""
    space = make_space(Case(
        "class Ending(BareNet):\n    rate = 2.0\n    def forward(self, source):\n"
        "        parts = [torch.tensor([self.rate]) for _ in range(2)]\n"
        "        for part in parts:\n            weakref.finalize(part, call_other)\n"
        "        if self.rate < 0:\n            raise KeyError('of the program')\n"
        "        return (source @ self.weight) * sum(parts)\n"
        "class Other(BareNet):\n    def forward(self, source):\n        return source * torch.tensor([3.0])\n"
        "other = Other()\ndef call_other():\n    other(torch.ones(4, 8))", "None", "None", "Ending()"))
    model, wrong = space["model"], []
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(space["other"])
        ctx.enable_region_replay(model)
        for call in range(CALLS_BEFORE + CALLS_AFTER):
            model.rate = -1.0 if call % 3 == 2 else 2.0
            source = torch.rand(4, WIDTH)
            try:
                result = model(source)
            except KeyError:
                continue
            finally:
                ctx.flush()
            with ctx.unrecorded():
                wrong += [] if torch.equal(result, type(model).forward(model, source)) else [call]
    return [f"the calls {wrong} are wrong"] if wrong else []


def judge_life_of_data() -> list[str]:
    """Look that the session holds no tensor from data: the program can swap it, and it ends with a refused forward."""
    space = make_space(Case(
        "import time\nENDS = []\nclass Swapping(BareNet):\n    def forward(self, source):\n"
        "        one, two = torch.tensor([2.0]), torch.tensor([3.0])\n        torch.utils.swap_tensors(one, two)\n"
        "        ENDS.append(weakref.ref(one))\n        time.time()\n        return (source @ self.weight) * one - two",
        "None", "None", "Swapping()"))
    model, problems = space["model"], []
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        for call in range(CALLS_BEFORE):
            source = torch.rand(4, WIDTH)
            result = model(source)
            ctx.flush()
            problems += [f"a tensor of the call {call} lives after it"] if space["ENDS"][-1]() is not None else []
            with ctx.unrecorded():
                problems += [] if torch.equal(result, type(model).forward(model, source)) else [f"the call {call} is wrong"]
    return problems[:2]


def judge_counts() -> list[str]:
    """Walk a chain of objects behind a model with many weights, and count the looks of the walk at a name of a namespace
    and the joins of the names for the watch.  Each object costs some looks, and all weights together cost one join.  After
    a forward, the pins ask each class one time and not each object."""
    space = make_space(Case(
        f"first = config\nfor place in range({CHAIN}):\n    first, first.inner = Config(), first\n"
        f"layers = nn.ParameterList(torch.rand(1) for place in range({CHAIN}))\n"
        "def make(read):\n    model = BareNet(read)\n    model.layers = layers\n    return model",
        "first.inner.scale", "None", "make(read)"))
    looks, joins, look = [], [], _PinWalk._reads_of_name

    class CountedNames(frozenset):
        """Names that count their joins."""

        def __or__(self, other: Any) -> frozenset:
            """Join the names, and keep that it happened."""
            joins.append(other)
            return frozenset(self) | other

    _PinWalk._reads_of_name = lambda walk, *asked: looks.append(asked) or look(walk, *asked)
    try:
        pins = ReplayPins(space["model"], frozenset())
    finally:
        _PinWalk._reads_of_name = look
    pins.known = CountedNames(pins.known)
    state = pins.pinned_state()
    problems = [] if len(pins.objects) > CHAIN else [f"the walk reaches {len(pins.objects)} objects of the chain"]
    questions, ask = [], replay_pins._facts_of_class
    replay_pins._facts_of_class = lambda cls: questions.append(cls) or ask(cls)
    try:
        written = pins.written()
    finally:
        replay_pins._facts_of_class = ask
    if written is not None or not 0 < len(questions) < CHAIN / 10:
        problems.append(f"the pins ask {len(questions)} classes for the writes of a forward, and find {written}")
    if len(looks) > MOST_LOOKS * CHAIN:
        problems.append(f"the walk looks {len(looks)} times at a name for a chain of {CHAIN} objects")
    if len(joins) != 1 or len(state[1]) < CHAIN:
        problems.append(f"{len(joins)} joins of the names for {len(state[1])} dicts")
    return problems


def judge_no_path() -> list[str]:
    """Let a forward run code whose file name has no real path, in a current folder that is gone, and look that no call
    raises."""
    names, problems, folder = ("<a text>", "a name with \udc80"), [], os.open(".", os.O_RDONLY)
    try:
        with tempfile.TemporaryDirectory() as gone:
            os.chdir(gone)
        for name in names:
            space: dict[str, Any] = {}
            # The judge of a call of C asks for the file of the code that calls.
            exec(compile("def load(): return float(2)", name, "exec"), space)  # noqa: S102 - the case is such code
            model = make_space(Case("", "load()", "None"))["model"]
            type(model).forward.__globals__["load"] = space["load"]
            with CrucibleNative() as ctx, torch.no_grad():
                ctx.enable_region_replay(model)
                try:
                    for _ in range(CALLS_BEFORE):
                        model(torch.rand(4, WIDTH))
                        ctx.flush()
                except (OSError, ValueError) as error:
                    problems.append(f"the call with code of {name!r} raises {type(error).__name__}")
                if not problems and not ctx.replay_outcomes[ReplayOutcome.DONE]:
                    problems.append(f"no call with code of {name!r} replays: {ctx.replay_refusal!r}")
    finally:
        os.fchdir(folder)
        os.close(folder)
    return problems


def judge_loud_objects() -> list[str]:
    """Let a forward use an object and a class that a compare, a hash and a truth run code of, and look that no step of
    the session asks for one."""
    problems = []
    for read in ("thing.scale * helper()", "float(np.clip(2.0, 0, len(thing)))", "float(np.clip(2.0, 0, thing.scale))",
                 "max([thing.scale], key=functools.cmp_to_key(thing))",
                 "max([1.0, thing.scale], key=lambda rate: rate if thing is not None else 0.0)"):
        space = make_space(Case(LOUD, read, "None"))
        with CrucibleNative() as ctx, torch.no_grad():
            ctx.enable_region_replay(space["model"])
            for _ in range(CALLS_BEFORE):
                try:
                    space["model"](torch.rand(4, WIDTH))
                except KeyError as error:
                    space["ASKED"].append(error.args[0])
                ctx.flush()
            replays = ctx.replay_outcomes[ReplayOutcome.DONE]
        problems += [f"{read} asks for {space['ASKED'][0]}"] if space["ASKED"] else []
        problems += [] if replays else [f"{read} gets no plan"]
    return problems


def judge_handler_with_no_code() -> list[str]:
    """Let a step fail while a method around a partial handles a signal, and look that the call gives its result."""
    before = signal.signal(signal.SIGUSR2, types.MethodType(functools.partial(print), 1))
    try:
        return judge_step(ReplayPins, "learn", fails=False)
    finally:
        signal.signal(signal.SIGUSR2, before)


def judge_two_keys() -> list[str]:
    """Let the forward give a memo of one entry two keys, which pushes one out at each call, and look at the refusal."""
    space = make_space(Case("@functools.lru_cache(maxsize=1)\ndef recall(key): return key + 1.0", "recall(0) * recall(1)", "None"))
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(space["model"])
        for _ in range(CALLS_BEFORE):
            space["model"](torch.rand(4, WIDTH))
            ctx.flush()
        refusal, stale = str(ctx.replay_refusal), ctx.replay_outcomes[ReplayOutcome.STALE]
    return [] if "a memo that is full" in refusal and not stale else [f"{stale} calls find another state: {refusal}"]


def judge_copied_names() -> list[str]:
    """Let a scope of contextlib and functools.wraps copy the names of a function, and look that no plan compares names."""
    space = make_space(Case(
        "import contextlib\n@contextlib.contextmanager\ndef scope():\n    yield 2.0\ndef load():\n    @functools.wraps(scope)\n"
        "    def give():\n        return 1.0\n    with scope() as rate:\n        return rate * give()", "load()", "None"))
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(space["model"])
        states, make_state = [], ReplayPins.pinned_state
        ReplayPins.pinned_state = lambda pins: states.append(make_state(pins)) or states[-1]
        try:
            for _ in range(CALLS_BEFORE):
                space["model"](torch.rand(4, WIDTH))
                ctx.flush()
        finally:
            ReplayPins.pinned_state = make_state
    has_names = not states or _names_in(states[-1])
    return ["the plan compares the names that a library copied"] if has_names else []


def judge_unread_memo() -> list[str]:
    """Let the program fill a memo that the forward names and does not call, and look that the plan stays."""
    space = make_space(Case("@functools.lru_cache(maxsize=None)\ndef recall(key): return [key]",
                            "recall(3)[0] if config.other > 1.0 else config.scale", "None"))
    model = space["model"]
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        for call in range(CALLS_BEFORE):
            space["recall"](call)
            model(torch.rand(4, WIDTH))
            ctx.flush()
        replays, stale = ctx.replay_outcomes[ReplayOutcome.DONE], ctx.replay_outcomes[ReplayOutcome.STALE]
    return [] if replays > CALLS_BEFORE // 2 and not stale else [f"{replays} calls replay, and {stale} find another state"]


def judge(name: str) -> list[str]:
    """Run one case, and compare each result with the one of the forward itself."""
    case = CASES[name]
    space = make_space(case)
    model, kept = space["model"], (torch.Tensor.__itruediv__,)
    wrong = []
    torch.manual_seed(7)
    try:
        with CrucibleNative() as ctx, torch.no_grad():
            ctx.enable_region_replay(model, ReplayFollow(every=1_000_000))
            for call in range(CALLS_BEFORE + CALLS_AFTER):
                if call == CALLS_BEFORE:
                    before = ctx.replay_outcomes[ReplayOutcome.DONE]
                    space["change"]()
                source_tensor = torch.rand(4, WIDTH)
                result = model(source_tensor)
                with ctx.unrecorded():
                    if not torch.equal(result, type(model).forward(model, source_tensor)):
                        wrong.append(call)
                ctx.flush()
            refusal = ctx.replay_refusal
    finally:
        torch.Tensor.__itruediv__ = kept[0]
        space["undo"]()
    problems = [f"the calls {wrong} give a wrong result"] if wrong else []
    if (before > 0) != case.has_plan:
        problems.append(f"{before} calls replay before the write, and the refusal is {refusal!r}")
    return problems


def main(names: list[str]) -> int:
    """Run the named cases, the cases of a part, or each case (run_cases)."""
    torch.set_num_threads(1)
    cases = {name: functools.partial(judge, name) for name in CASES}
    return run_cases("test_late_writes", {**cases, "first plan of a dropout": judge_first_plan,
                                          "garbage of a prepare": judge_garbage,
                                          "error of a step": judge_steps,
                                          "error of the program in a step": judge_late_errors,
                                          "code with no path": judge_no_path,
                                          "object with a loud compare": judge_loud_objects,
                                          "handler with no code": judge_handler_with_no_code,
                                          "two keys of a memo with one entry": judge_two_keys,
                                          "list that nobody reads": judge_unread_list,
                                          "memo that nobody calls": judge_unread_memo,
                                          "names that a library copies": judge_copied_names,
                                          "counts of the walk": judge_counts, "titles of the cases": judge_titles,
                                          "alias of an argument": judge_alias_of_argument,
                                          "address that comes back": judge_ended_data,
                                          "end of a tensor that calls a model": judge_end_that_calls,
                                          "life of a tensor from data": judge_life_of_data}, names)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

#!/usr/bin/env python3
"""The prepare and the keep of a region replay refuse a pinned state of another shape than the one that each replay reads.

The pins give the two entries a tuple of eight tuples (PinnedPart of
replay_module.cpp).  Each replay then reads the references and the objects
with no check of its own, so the entry judges each part one time: its shape,
and the types that the module reads.

    refused   each case with a wrong part raises a TypeError that names the
              part.  A cell in the place of its content, a count of items that
              does not divide, a part that is no tuple, and a probe that is no
              builtin function are such cases
    taken     the right shape passes the judge, and the prepare then refuses
              the handle 0, which names no Vigil
"""

from __future__ import annotations

import sys
from collections import OrderedDict
from collections.abc import Callable
from pathlib import Path
from types import CellType, FunctionType, ModuleType

# A caller starts this file by its path, so the vessel directory is not always
# on the import path.
sys.path.insert(0, str(Path(__file__).resolve().parent))

from crucible_native import _DispatchLib  # noqa: E402


class Holder:
    """An object with a __dict__."""


def scale(value: float) -> float:
    """Return the double of a number: a function that a forward calls."""
    return value * 2.0


def give_limit() -> int:
    """Return the limit of the recursion through a function of Python, whose call can run the collector."""
    return sys.getrecursionlimit()


# The parts of a right pinned state, in the order of PinnedPart.
CELL = CellType(1)
HOLDER = Holder()
LIMIT = sys.getrecursionlimit()
RIGHT = {
    "dicts": ({},),
    "globals": ((globals(), frozenset({"scale"})),),
    "types": (Holder,),
    "functions": (scale,),
    "references": (0, CELL, CELL.cell_contents, 0, Holder, Holder.__name__, 1, scale, scale.__qualname__, 3, scale,
                   scale.__doc__),
    "objects": (HOLDER, Holder, vars(HOLDER)),
    "probes": ((sys.getrecursionlimit, LIMIT),),
    "lists": (([1], (1,)), (OrderedDict(a=1, b=2), ("a", "b"))),
}

# The name of a case, the part that it changes, and its value.
WRONG = (
    ("a list of dicts", "dicts", [{}]),
    ("a dict that is a number", "dicts", (3,)),
    ("a globals dict with no names", "globals", ((globals(),),)),
    ("a type that is an object", "types", (HOLDER,)),
    ("a function that is a type", "functions", (Holder,)),
    ("a list of cells", "references", [0, CELL, 1]),
    ("a cell with no content", "references", (0, CELL)),
    ("a number in the place of a cell", "references", (0, 1, CELL)),
    ("a second cell that is a number", "references", (0, CELL, 1, 0, 2, 3)),
    ("a number in the place of the objects", "objects", 3),
    ("an object with no dict", "objects", (HOLDER, Holder)),
    ("one item too many", "objects", (HOLDER, Holder, vars(HOLDER), HOLDER)),
    ("a list of probes", "probes", [(sys.getrecursionlimit, LIMIT)]),
    ("a probe with no value", "probes", ((sys.getrecursionlimit,),)),
    ("a probe that is a function of Python", "probes", ((give_limit, LIMIT),)),
    ("a second probe that is a function of Python", "probes", ((sys.getrecursionlimit, LIMIT), (give_limit, LIMIT))),
    ("a probe that is a class", "probes", ((int, 0),)),
    ("a name of an object", "references", (0, HOLDER, "Holder")),
    ("a name of a class of C", "references", (1, int, "int")),
    ("a text of a class", "references", (3, Holder, Holder.__doc__)),
    ("a seventh field of a function", "references", (6, scale, None)),
    ("a list with no items", "lists", (([1],),)),
    ("a tuple in the place of a list", "lists", (((1,), (1,)),)),
    ("a dict in the place of an OrderedDict", "lists", (({"a": 1}, ("a",)),)),
    ("a list in the place of the keys", "lists", ((OrderedDict(a=1), ["a"]),)),
    ("a list in the place of the items", "lists", (([1], [1]),)),
)


def error_of(call: Callable[[], object]) -> BaseException | None:
    """Return the error of a call, or None when it gives a result."""
    try:
        call()
    except Exception as error:  # noqa: BLE001 - the test judges each error
        return error
    return None


def error_of_prepare(module: ModuleType, parts: dict[str, object]) -> BaseException | None:
    """Return the error of a prepare with the pinned state of parts and no tensor, or None when it gives an outcome."""
    return error_of(lambda: module.prepare(0, tuple(parts.values()), (), (), (), (None,), False))


def main() -> int:
    """Run each case and report."""
    if not isinstance(scale, FunctionType):
        print("  FAIL: the function of the cases is no function of Python")
        return 1
    module = _DispatchLib().replay_module()
    problems = []
    for name, part, value in WRONG:
        parts = RIGHT | {part: value}
        for entry, error in (("prepare", error_of_prepare(module, parts)),
                             ("keep", error_of(lambda state=tuple(parts.values()): module.keep(0, state)))):
            if type(error) is not TypeError or part not in str(error):
                problems.append(f"{name}: the entry {entry} gives {error!r}, not a TypeError that names the {part}")
    error = error_of_prepare(module, RIGHT)
    if type(error) is not module.HandleStatusError:
        problems.append(f"the right shape: the prepare gives {error!r}, not the refusal of the handle 0")
    for line in problems:
        print(f"  FAIL: {line}")
    if problems:
        return 1
    print("test_pinned_state: each check passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())

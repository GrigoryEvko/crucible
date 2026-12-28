#!/usr/bin/env python3
"""The prepare of a region replay refuses a pinned state of another shape than the one that each replay reads.

The pins give the prepare a tuple of nine tuples (PinnedPart of
replay_module.cpp).  Each replay then reads the references, the objects and the sets
with no check of its own, so the prepare judges each part one time: its shape,
and the types that the module reads.

    refused   each case with a wrong part raises a TypeError that names the
              part.  A cell in the place of its content, a count of items that
              does not divide, and a part that is no tuple are such cases
    taken     the right shape passes the judge, and the prepare then refuses
              the handle 0, which names no Vigil
"""

from __future__ import annotations

import sys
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


# The parts of a right pinned state, in the order of PinnedPart.
CELL = CellType(1)
HOLDER = Holder()
RIGHT = {
    "dicts": ({},),
    "globals": ((globals(), frozenset({"scale"})),),
    "types": (Holder,),
    "functions": (scale,),
    "references": (False, CELL, CELL.cell_contents, False, Holder, Holder.__name__, True, scale, scale.__qualname__),
    "objects": (HOLDER, Holder, vars(HOLDER)),
    "sets": ({"a name"}, frozenset()),
    "probes": ((int, 0),),
    "lists": (([1], (1,)),),
}

# The name of a case, the part that it changes, and its value.
WRONG = (
    ("a list of dicts", "dicts", [{}]),
    ("a dict that is a number", "dicts", (3,)),
    ("a globals dict with no names", "globals", ((globals(),),)),
    ("a type that is an object", "types", (HOLDER,)),
    ("a function that is a type", "functions", (Holder,)),
    ("a list of cells", "references", [False, CELL, 1]),
    ("a cell with no content", "references", (False, CELL)),
    ("a number in the place of a cell", "references", (False, 1, CELL)),
    ("a second cell that is a number", "references", (False, CELL, 1, False, 2, 3)),
    ("a number in the place of the objects", "objects", 3),
    ("an object with no dict", "objects", (HOLDER, Holder)),
    ("one item too many", "objects", (HOLDER, Holder, vars(HOLDER), HOLDER)),
    ("a list of sets", "sets", [set()]),
    ("a set that is a dict", "sets", ({},)),
    ("a list of probes", "probes", [(int, 0)]),
    ("a probe with no value", "probes", ((int,),)),
    ("a name of an object", "references", (False, HOLDER, "Holder")),
    ("a name of a class of C", "references", (True, int, "int")),
    ("a list with no items", "lists", (([1],),)),
    ("a tuple in the place of a list", "lists", (((1,), (1,)),)),
    ("a list in the place of the items", "lists", (([1], [1]),)),
)


def error_of_prepare(module: ModuleType, parts: dict[str, object]) -> BaseException | None:
    """Return the error of a prepare with the pinned state of parts and no tensor, or None when it gives an outcome."""
    try:
        module.prepare(0, tuple(parts.values()), (), (), (), None, False)
    except Exception as error:  # noqa: BLE001 - the test judges each error
        return error
    return None


def main() -> int:
    """Run each case and report."""
    if not isinstance(scale, FunctionType):
        print("  FAIL: the function of the cases is no function of Python")
        return 1
    module = _DispatchLib().replay_module()
    problems = []
    for name, part, value in WRONG:
        error = error_of_prepare(module, RIGHT | {part: value})
        if type(error) is not TypeError or part not in str(error):
            problems.append(f"{name}: the prepare gives {error!r}, not a TypeError that names the {part}")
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

#!/usr/bin/env python3
"""A fact of a tensor that the program holds and that no op takes ends the plan when it changes.

A forward can ask a parameter, a buffer or another held tensor for a fact, such
as its sizes, and give the tensor to no op.  Then the region does not know the
tensor.  So the trace keeps each held tensor that the forward asked, and each
replay compares its place (CallTensors of crucible_fallback.cpp).

    read NAME    the forward reads a fact in one form, from a buffer and from an
                 attribute.  The calls replay, the program changes the tensor in
                 place, each later call gives the result of the forward itself, and
                 the calls replay again
    place NAME   the same for each place that can hold a tensor, with two forms
    refused NAME a fact that no plan compares, and a read in another thread, give
                 no replay
    unheld NAME  a tensor in an object that the walk does not follow gives no
                 replay.  It lived before the forward, and no pin holds it
    made         a tensor that the forward makes, a view of an argument and a view
                 of a parameter are no unheld ones, so the calls replay
    number       a plain number in a collections.UserDict ends the plan when it
                 changes
    same object  a forward asks if a method gives the tensor itself back.  After the
                 change the method runs an op, which only a buffer can go to
    error of an index
                 a forward catches the error of an index past the end, which comes
                 before an op.  After the change the index runs an op
    used         the weight of a layer, which an op takes and which the forward asks,
                 ends the plan when the state of its gradient changes
    many         a forward that hides which tensor it asks still replays with many
                 parameters, and a change of each one ends the plan
    fallback     with no reader of names, each held tensor counts

Usage:
    python test_held_facts.py [CASE ...]

Exit 0 when each case passes, 1 otherwise.
"""

from __future__ import annotations

import collections
import enum
import functools
import itertools
import operator
import sys
import threading
import types
import weakref
import zlib
from collections.abc import Callable
from pathlib import Path
from typing import Any

import torch
from torch import nn

sys.path.insert(0, str(Path(__file__).resolve().parent))

from case_runner import run_cases
from crucible_native import CrucibleNative, ReplayOutcome, _DispatchLib

SIZE = 4
# The calls before the change and after it.
CALLS = 20

Read = Callable[[torch.Tensor, torch.Tensor], Any]
Change = Callable[[torch.Tensor], Any]

TABLE = torch.ones(SIZE)
HOLDER = types.SimpleNamespace(table=torch.ones(SIZE))
BOX = collections.UserDict(table=torch.ones(SIZE), scale=2.0)


class Tables(enum.Enum):
    """The tables of a program."""

    FIRST = torch.ones(SIZE)


@functools.lru_cache
def cached_table() -> torch.Tensor:
    """Make a table one time."""
    return torch.ones(SIZE)


SHAPE_OF, SHAPE_GET, HELD_NUMEL = operator.attrgetter("shape"), torch.Tensor.shape.__get__, functools.partial(torch.numel)


def give(make: Callable[[], torch.Tensor]) -> Change:
    """A change that gives a tensor the bytes, the sizes and the element type of another one."""
    return lambda tensor: setattr(tensor, "data", make())


to_sizes = give(lambda: torch.ones(SIZE + 1))
to_short = give(lambda: torch.ones(1))
to_type = give(lambda: torch.ones(SIZE, dtype=torch.float64))
to_stride = give(lambda: torch.ones(2 * SIZE)[::2])
to_offset = give(lambda: torch.ones(2 * SIZE)[SIZE:])


def by_match(tensor: torch.Tensor) -> int:
    """Read the sizes with a pattern."""
    match tensor:
        case torch.Tensor(shape=(size,)):
            return size
    return 0


def by_error(tensor: torch.Tensor) -> bool:
    """Read the sizes by the error of an index, which comes before an op runs."""
    try:
        tensor[SIZE]
    except IndexError:
        return True
    return False


def in_thread(read: Callable[[], Any]) -> Any:
    """Give the answer of a read that another thread does."""
    found: list[Any] = []
    thread = threading.Thread(target=lambda: found.append(read()))
    thread.start()
    thread.join()
    return found[0]


# Each form of a read, which takes the held tensor and the argument, with a change of its answer.
READS: dict[str, tuple[Read, Change]] = {
    "requires_grad": (lambda held, _: held.requires_grad, lambda held: held.requires_grad_(True)),
    "shape": (lambda held, _: held.shape, to_sizes),
    "shape after resize_": (lambda held, _: held.shape, lambda held: held.resize_(SIZE + 1)),
    "size()": (lambda held, _: held.size(0), to_sizes),
    "ndim": (lambda held, _: held.ndim, lambda held: held.unsqueeze_(0)),
    "len": (lambda held, _: len(held), to_sizes),
    "numel": (lambda held, _: torch.numel(held), to_sizes),
    "stride": (lambda held, _: held.stride(), to_stride),
    "storage_offset": (lambda held, _: held.storage_offset(), to_offset),
    "is_contiguous": (lambda held, _: held.is_contiguous(), to_stride),
    "dtype": (lambda held, _: held.dtype, to_type),
    "type()": (lambda held, _: held.type(), to_type),
    "is_floating_point": (lambda held, _: torch.is_floating_point(held), give(lambda: torch.ones(SIZE).int())),
    "isinstance": (lambda held, _: isinstance(held, torch.FloatTensor), to_type),
    "data": (lambda held, _: held.data.shape, to_sizes),
    "pattern": (lambda held, _: by_match(held), to_sizes),
    "getattr with a computed name": (lambda held, _: getattr(held, "sha" + str("pe")), to_sizes),
    "attrgetter in a map": (lambda held, _: next(map(SHAPE_OF, [held])), to_sizes),
    "descriptor": (lambda held, _: torch.Tensor.shape.__get__(held), to_sizes),
    "descriptor in a map": (lambda held, _: next(map(SHAPE_GET, [held])), to_sizes),
    "super": (lambda held, _: super(torch.Tensor, held).shape, to_sizes),
    "len in a map": (lambda held, _: next(map(len, [held])), to_sizes),
    "numel in a map": (lambda held, _: next(map(torch.numel, [held])), to_sizes),
    "size in a map": (lambda held, _: next(map(torch.Tensor.size, [held])), to_sizes),
    "numel in a partial": (lambda held, _: HELD_NUMEL(held), to_sizes),
    "numel as a key": (lambda held, _: max([torch.ones(2), held], key=torch.numel) is held, to_short),
    "numel in a groupby": (lambda held, _: next(itertools.groupby([held], torch.numel))[0], to_sizes),
    "element type by the function of to": (lambda held, source: torch.Tensor.to(source, held).dtype, to_type),
    "element type by to in a map": (lambda held, source: next(map(source.to, [held])).dtype, to_type),
    "class of the element type in a map": (
        lambda held, _: next(map(torch.FloatTensor.__instancecheck__, [held])), to_type),
    "isinstance in a map": (lambda held, _: next(map(isinstance, [held], [torch.FloatTensor])), to_type),
    "function with a later tensor": (lambda held, source: torch._C._any_requires_grad(source, held),
                                     lambda held: held.requires_grad_(True)),
}
# Facts that no plan compares.
REFUSED: dict[str, Read] = {
    "_view_func": lambda held, source: held._view_func(source) is None,
    "_view_func_unsafe": lambda held, source: held._view_func_unsafe(source) is None,
    "__weakref__": lambda held, _: held.__weakref__ is None,
    "count of the weak references": lambda held, _: weakref.getweakrefcount(held),
    "weak references": lambda held, _: len(weakref.getweakrefs(held)),
    "bytes of the storage": lambda held, _: torch._C._has_storage_data(held),
    "sizes in a thread": lambda held, _: in_thread(lambda: held.shape),
    "count of the writes in a thread": lambda held, _: in_thread(lambda: held._version),
    "numbers in a thread": lambda held, _: in_thread(held.tolist),
}


class Asking(nn.Module):
    """A layer times a number of a fact of a held tensor."""

    def __init__(self, read: Read, find: Callable[[Asking], torch.Tensor]) -> None:
        """Make the layer and the held tensors, and keep the two functions."""
        super().__init__()
        self.read, self.find = read, find
        self.lin = nn.Linear(SIZE, SIZE)
        self.weight = nn.Parameter(torch.ones(SIZE), requires_grad=False)
        self.register_buffer("unused", torch.ones(SIZE))
        self.table = torch.ones(SIZE)
        self.pair = (torch.ones(SIZE), 1)
        self.names = {"table": torch.ones(SIZE)}

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Run the layer."""
        return self.lin(source) * float(1 + zlib.crc32(str(self.read(self.find(self), source)).encode()) % 997)


PLACES: dict[str, Callable[[Asking], torch.Tensor]] = {
    "parameter": lambda model: model.weight,
    "buffer": lambda model: model.unused,
    "attribute": lambda model: model.table,
    "tuple": lambda model: model.pair[0],
    "dict": lambda model: model.names["table"],
    "global": lambda _model: TABLE,
    "namespace": lambda _model: HOLDER.table,
    "mapping of a library": lambda _model: BOX["table"],
    "enum": lambda _model: Tables.FIRST.value,
}
# The places that the walk does not follow.
UNHELD: dict[str, Callable[[Asking], torch.Tensor]] = {
    "memo": lambda _model: cached_table(),
    "module of torch": lambda _model: torch.table_of_test,
    "class of torch": lambda model: model.lin.table_of_test,
}


def is_right(ctx: CrucibleNative, model: nn.Module) -> bool:
    """Call the model on a new input, and compare the result with the one of its own forward."""
    source = torch.rand(SIZE)
    result = model(source)
    with ctx.unrecorded():
        same = torch.equal(result, type(model).forward(model, source))
    ctx.flush()
    return same


def judge_read(read: Read, change: Change, find: Callable[[Asking], torch.Tensor]) -> list[str]:
    """Replay a forward that reads a fact, change the fact in place, and replay again."""
    torch.manual_seed(1)
    for tensor in (TABLE, HOLDER.table, BOX["table"], Tables.FIRST.value):
        tensor.requires_grad_(False)
        tensor.data = torch.ones(SIZE)
    model = Asking(read, find)
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        wrong = [call for call in range(CALLS) if not is_right(ctx, model)]
        first = ctx.replay_outcomes[ReplayOutcome.DONE]
        change(find(model))
        wrong += [call for call in range(CALLS, 2 * CALLS) if not is_right(ctx, model)]
        second, refusal = ctx.replay_outcomes[ReplayOutcome.DONE] - first, ctx.replay_refusal
    problems = [f"the calls {wrong} give a wrong result"] if wrong else []
    if first == 0 or second == 0:
        problems.append(f"{first} calls replay before the change and {second} after it, and the refusal is {refusal!r}")
    return problems


def judge_each_place(read: Read, change: Change) -> list[str]:
    """Judge a read of a buffer and of an attribute."""
    return [f"{place}: {problem}" for place in ("buffer", "attribute")
            for problem in judge_read(read, change, PLACES[place])]


def judge_place(find: Callable[[Asking], torch.Tensor]) -> list[str]:
    """Judge two forms of a read at one place."""
    return [f"{name}: {problem}" for name in ("requires_grad", "shape") for problem in judge_read(*READS[name], find)]


def judge_refused(read: Read, find: Callable[[Asking], torch.Tensor] = PLACES["buffer"], text: str = "") -> list[str]:
    """Call a forward that reads a fact which no plan compares, and look for a text in the refusal."""
    model = Asking(read, find)
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        wrong = [call for call in range(CALLS) if not is_right(ctx, model)]
        replays, refusal = ctx.replay_outcomes[ReplayOutcome.DONE], ctx.replay_refusal
    is_refused = replays == 0 and refusal is not None and text in refusal and not wrong
    return [] if is_refused else [f"{replays} calls replay, the calls {wrong} are wrong, and the refusal is {refusal!r}"]


def judge_unheld(find: Callable[[Asking], torch.Tensor]) -> list[str]:
    """Ask a tensor of an unknown place for its sizes, by a name and by a call of a function of C."""
    cached_table()
    torch.table_of_test = nn.Linear.table_of_test = torch.ones(SIZE)
    try:
        return [f"{name}: {problem}" for name in ("shape", "numel")
                for problem in judge_refused(READS[name][0], find, "the walk of its Python state did not find")]
    finally:
        del torch.table_of_test, nn.Linear.table_of_test


class Making(nn.Module):
    """A layer times the sizes of tensors that the forward makes or views."""

    def __init__(self) -> None:
        """Make the layer."""
        super().__init__()
        self.lin = nn.Linear(SIZE, SIZE)

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Run the layer."""
        made = (torch.zeros(3), source.data, source.view(2, 2), self.lin.weight.data, self.lin.weight.detach(), source * 2.0)
        return self.lin(source) * float(sum(tensor.shape[0] + torch.numel(tensor) for tensor in made))


class Numbered(nn.Module):
    """A layer times a number in a mapping of a library."""

    def __init__(self) -> None:
        """Make the layer."""
        super().__init__()
        self.lin = nn.Linear(SIZE, SIZE)

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Run the layer."""
        return self.lin(source) * BOX["scale"]


def judge_number(model: nn.Module, change: Callable[[], None]) -> list[str]:
    """Replay a model, change something, and replay it again."""
    problems = []
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        for name in ("before", "after"):
            before = ctx.replay_outcomes[ReplayOutcome.DONE]
            wrong = [call for call in range(CALLS) if not is_right(ctx, model)]
            if wrong or ctx.replay_outcomes[ReplayOutcome.DONE] == before:
                problems.append(f"{name} the change, the calls {wrong} are wrong, or no call replays: "
                                f"{ctx.replay_refusal!r}")
            change()
    return problems


class Used(nn.Module):
    """A layer whose forward asks its own weight for the sizes."""

    def __init__(self) -> None:
        """Make the layer."""
        super().__init__()
        self.lin = nn.Linear(SIZE, SIZE)

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Run the layer."""
        return self.lin(source) * float(self.lin.weight.shape[0])


def judge_used() -> list[str]:
    """Change the state of the gradient of a tensor that an op takes."""
    model, problems = Used(), []
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        for state in (True, False):
            model.lin.weight.requires_grad_(state)
            before = ctx.replay_outcomes[ReplayOutcome.DONE]
            wrong = [call for call in range(CALLS) if not is_right(ctx, model)]
            if wrong or ctx.replay_outcomes[ReplayOutcome.DONE] == before:
                problems.append(f"with requires_grad {state}, the calls {wrong} are wrong, or no call replays")
    return problems


class Many(nn.Module):
    """A layer times the count of the elements of many parameters, which a function of C counts."""

    def __init__(self, count: int) -> None:
        """Make the layer and the parameters."""
        super().__init__()
        self.lin = nn.Linear(SIZE, SIZE)
        self.tables = nn.ParameterList(nn.Parameter(torch.ones(2), requires_grad=False) for _ in range(count))

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Run the layer."""
        return self.lin(source) * float(sum(map(torch.numel, self.tables)))


def judge_many() -> list[str]:
    """Change some of the parameters, one after the other."""
    model, problems = Many(40), []
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        for place in (None, 0, 17, 39):
            if place is not None:
                model.tables[place].data = torch.ones(3)
            before = ctx.replay_outcomes[ReplayOutcome.DONE]
            wrong = [call for call in range(CALLS) if not is_right(ctx, model)]
            if wrong or ctx.replay_outcomes[ReplayOutcome.DONE] == before:
                problems.append(f"after a change of {place}, the calls {wrong} are wrong, or no call replays: "
                                f"{ctx.replay_refusal}")
    return problems


def judge_fallback() -> list[str]:
    """Read the sizes with no reader of names, as with another version of CPython."""
    replay_module = _DispatchLib().replay_module()
    kept = replay_module.reads_names
    replay_module.reads_names = False
    try:
        return judge_each_place(*READS["shape"])
    finally:
        replay_module.reads_names = kept


CASES: dict[str, Callable[[], list[str]]] = {
    **{f"read {name}": functools.partial(judge_each_place, *row) for name, row in READS.items()},
    **{f"place {name}": functools.partial(judge_place, find) for name, find in PLACES.items()},
    **{f"refused {name}": functools.partial(judge_refused, read) for name, read in REFUSED.items()},
    **{f"unheld {name}": functools.partial(judge_unheld, find) for name, find in UNHELD.items()},
    "made": lambda: judge_number(Making(), lambda: None),
    "number": lambda: judge_number(Numbered(), lambda: BOX.update(scale=BOX["scale"] + 1.0)),
    "same object": lambda: judge_read(lambda held, _: held.contiguous() is held, to_stride, PLACES["buffer"]),
    "error of an index": lambda: judge_read(lambda held, _: by_error(held), to_sizes, PLACES["buffer"]),
    "used": judge_used,
    "many": judge_many,
    "fallback": judge_fallback,
}


def main(names: list[str]) -> int:
    """Run the named cases, or each case (run_cases)."""
    torch.set_num_threads(1)
    return run_cases("test_held_facts", CASES, names)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

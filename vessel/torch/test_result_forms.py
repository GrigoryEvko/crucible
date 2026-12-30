#!/usr/bin/env python3
"""A replay gives the containers, the constants and the tensors that the forward returned, in the same form.

Each case calls a forward with another source each time, and it compares each
result with the one of eager: the class of each container, the order of the keys,
each constant, the bits of each tensor, the tensors that are one object, the tensors
that share a storage, and the ones that are the argument.

    built       a forward that returns a tuple, a list, a dict, an OrderedDict, a named
                tuple, a result class of torch, a dataclass or the output of a library
                replays, and each call gives new containers
    refused     a result that a replay cannot build gives no replay, and the refusal
                names what stands in the way
    constants   a constant of the program that changes ends the plan, and a constant that
                each call makes anew gives no plan
    compared    a follow tells each difference between two forms, two constants and two
                tensors
    model       a small decoder that returns an output object with the logits, the hidden
                states and the keys and values of each layer replays

Usage:
    python test_result_forms.py [CASE ...]

Exit 0 when each case passes, 1 otherwise.
"""

from __future__ import annotations

import collections
import dataclasses
import enum
import functools
import itertools
import random
import sys
import time
import types
from collections.abc import Callable
from pathlib import Path
from typing import Any, NamedTuple, Self

import torch
from torch import nn

sys.path.insert(0, str(Path(__file__).resolve().parent))

from case_runner import run_cases
from crucible_native import CrucibleNative, ReplayOutcome, is_same_result
from result_form import MOST_PARTS, read_result

SIZE = 4
CALLS = 40
# The call that changes a constant.  A plan has its proof long before it.
CHANGE = 25


class Pair(NamedTuple):
    """A named tuple of two values."""

    first: Any
    second: Any


class Twins(Pair):
    """A named tuple whose constructor takes another count of arguments than its fields."""

    __slots__ = ()

    def __new__(cls, value: Any) -> Self:
        """Hold the value two times."""
        return tuple.__new__(cls, (value, value))


class Mode(enum.Enum):
    """A constant of the program."""

    FAST = 1


@dataclasses.dataclass
class Output:
    """A result of a class of the program."""

    hidden: Any
    count: int = 1


@dataclasses.dataclass(frozen=True, slots=True)
class SlottedOutput:
    """A result that nobody can write, with no __dict__."""

    hidden: Any
    count: int = 1


class CountedOutput(Output):
    """A result whose constructor the program changes."""

    def __init__(self, hidden: Any) -> None:
        """Hold the tensor and the number 1."""
        super().__init__(hidden, 1)


def start_with_two(self: CountedOutput, hidden: Any) -> None:
    """Another constructor of CountedOutput."""
    Output.__init__(self, hidden, 2)


class LibraryOutput(collections.OrderedDict):
    """The output class of a library of models: each field that is not None is an item and an attribute."""

    def __post_init__(self) -> None:
        """Keep the items."""
        for field in dataclasses.fields(self):
            value = getattr(self, field.name)
            if value is not None:
                self[field.name] = value

    def __setitem__(self, key: str, value: Any) -> None:
        """Set the item and the attribute."""
        super().__setitem__(key, value)
        super().__setattr__(key, value)

    def __setattr__(self, name: str, value: Any) -> None:
        """Set the attribute, and the item of the same name."""
        if name in self.keys() and value is not None:
            super().__setitem__(name, value)
        super().__setattr__(name, value)

    def __getitem__(self, key: Any) -> Any:
        """The item of a name, or the item at a position."""
        return super().__getitem__(key) if isinstance(key, str) else tuple(self.values())[key]


@dataclasses.dataclass
class DecoderOutput(LibraryOutput):
    """The output of the decoder."""

    logits: Any = None
    hidden_states: Any = None
    past: Any = None
    attentions: Any = None


class NoState:
    """A mark with no state."""

    __slots__ = ()


class Plain:
    """An object that gets its attributes from outside."""


class SharedState(Plain):
    """All objects share the __dict__ that the class holds."""

    state: dict[str, Any] = {"count": 1}

    def __init__(self) -> None:
        """Take the state of the class."""
        self.__dict__ = self.state


class OwnDict(dict):
    """A dict whose items are its attributes, because it is its own __dict__."""

    def __init__(self, **items: Any) -> None:
        """Hold the items."""
        super().__init__(**items)
        self.__dict__ = self


class OwnOrderedDict(collections.OrderedDict):
    """The same with an OrderedDict."""

    def __init__(self, **items: Any) -> None:
        """Hold the items."""
        super().__init__(**items)
        self.__dict__ = self


# The classes of the objects that a description takes apart.
OBJECTS = (Output, SlottedOutput, Plain)
COUNTER = itertools.count()


class Net(nn.Module):
    """A layer, a function of the forward, and state of the program that the function can return."""

    def __init__(self, compute: Callable[[Net, torch.Tensor], Any]) -> None:
        """Keep the function, and make the layer and the state."""
        super().__init__()
        self.compute = compute
        self.lin = nn.Linear(SIZE, SIZE)
        self.scale = 2.0
        self.options = {"width": SIZE}
        self.widths = [SIZE, SIZE]
        self.pair = ([SIZE], SIZE)
        self.config = Output(None)

    def forward(self, source: torch.Tensor) -> Any:
        """Run the function."""
        return self.compute(self, source)


def return_layers(net: Net, source: torch.Tensor) -> tuple[torch.Tensor, ...]:
    """The activation of each of 12 steps, and a write into the last one after the forward kept it."""
    kept = []
    for _ in range(12):
        source = net.lin(source).relu()
        kept.append(source)
    source.mul_(3.0)
    return tuple(kept)


def return_twice(net: Net, source: torch.Tensor) -> tuple[torch.Tensor, list[torch.Tensor]]:
    """One tensor in two places."""
    hidden = net.lin(source)
    return hidden, [hidden]


def return_with_view(net: Net, source: torch.Tensor) -> tuple[torch.Tensor, torch.Tensor]:
    """A tensor and a view of it."""
    hidden = net.lin(source)
    return hidden, hidden[:, 1:]


def return_two_objects(net: Net, source: torch.Tensor) -> tuple[torch.Tensor, torch.Tensor]:
    """A tensor and a view with its own sizes and strides, so both are one value of the region."""
    hidden = net.lin(source)
    return hidden, hidden.view_as(hidden)


def return_element(net: Net, source: torch.Tensor) -> tuple[torch.Tensor, float]:
    """A tensor and one of its elements as a number."""
    hidden = net.lin(source)
    return hidden, hidden[0, 0].item()


@functools.cache
def make_rows() -> list[int]:
    """One list that each call gives again."""
    return [1, 2]


def return_shared_list(net: Net, source: torch.Tensor) -> tuple[list[torch.Tensor], dict[str, list[torch.Tensor]]]:
    """One list in two places."""
    rows = [net.lin(source)]
    return rows, {"rows": rows}


def return_list_in_itself(net: Net, source: torch.Tensor) -> list[Any]:
    """A list that holds itself."""
    rows: list[Any] = [net.lin(source)]
    rows.append(rows)
    return rows


def return_one_dict_of_two(net: Net, source: torch.Tensor) -> tuple[Plain, Plain]:
    """Two objects with one __dict__."""
    first, second = Plain(), Plain()
    first.hidden = net.lin(source)
    second.__dict__ = first.__dict__
    return first, second


def return_with_dict(net: Net, source: torch.Tensor) -> dict[str, Any]:
    """The __dict__ of an object beside the object, on both sides of it."""
    first, second = Plain(), Plain()
    first.hidden, second.hidden = net.lin(source), source * 2.0
    return {"object": first, "its fields": vars(first), "fields": vars(second), "their object": second}


def return_view_of(alias: Callable[[torch.Tensor], torch.Tensor],
                   first: slice) -> Callable[[Net, torch.Tensor], tuple[torch.Tensor, torch.Tensor]]:
    """A forward that returns a tensor or a part of it, and a view of an alias of the tensor."""

    def compute(net: Net, source: torch.Tensor) -> tuple[torch.Tensor, torch.Tensor]:
        """The two tensors."""
        hidden = net.lin(source)
        return hidden if first == slice(None) else hidden[first], alias(hidden)[:2]

    return compute


def return_id(net: Net, source: torch.Tensor) -> tuple[list[torch.Tensor], int]:
    """A list and its id."""
    rows = [net.lin(source)]
    return rows, id(rows)


# Each forward that must replay.
BUILT: dict[str, Callable[[Net, torch.Tensor], Any]] = {
    "tuple of one": lambda net, source: (net.lin(source),),
    "tuple of two": lambda net, source: (net.lin(source), net.lin(source).relu()),
    "list": lambda net, source: [net.lin(source), net.lin(source).relu()],
    "dict": lambda net, source: {"second": net.lin(source), "first": net.lin(source).relu()},
    "dict of one": lambda net, source: {"hidden": net.lin(source)},
    "dict with other keys": lambda net, source: {0: net.lin(source), (1, "a"): source * 2.0, None: 1, Mode.FAST: 2},
    "OrderedDict": lambda net, source: collections.OrderedDict(second=net.lin(source), first=source * 2.0),
    "named tuple": lambda net, source: Pair(net.lin(source), second=None),
    "named tuple with a constructor": lambda net, source: Twins(net.lin(source)),
    "result class of torch": lambda net, source: net.lin(source).max(dim=1),
    "result class of torch in a dict": lambda net, source: {"most": torch.topk(net.lin(source), 2), "source": source},
    "containers in containers": lambda net, source: {"rows": [(net.lin(source), [source * 2.0]), {}], "none": None},
    "dataclass": lambda net, source: Output(net.lin(source)),
    "dataclass in a list": lambda net, source: [Output(net.lin(source), 2), Output([source * 2.0])],
    "dataclass with slots": lambda net, source: SlottedOutput(net.lin(source)),
    "output of a library": lambda net, source: DecoderOutput(net.lin(source), (source * 2.0, source * 3.0)),
    "dict that is its own __dict__": lambda net, source: OwnDict(hidden=net.lin(source), count=1),
    "OrderedDict that is its own __dict__": lambda net, source: OwnOrderedDict(hidden=net.lin(source), count=1),
    "two objects with one __dict__": return_one_dict_of_two,
    "object beside its __dict__": return_with_dict,
    "named tuple of constants": lambda net, source: (net.lin(source), Pair(1, "text")),
    "id of what the program holds": lambda net, source: (net.lin(source), id(net.lin), id(net.config), id(Output)),
    "one list in two places": return_shared_list,
    "one tensor in two places": return_twice,
    "argument": lambda net, source: (source, net.lin(source)),
    "view of a returned tensor": return_with_view,
    "two views of a tensor": lambda net, source: net.lin(source).chunk(2, dim=1),
    "two views that overlap": return_view_of(lambda hidden: hidden, slice(1, None)),
    "constants": lambda net, source: (net.lin(source), net.scale, source.shape, source.dtype, True, "text", Mode.FAST,
                                      float("nan"), (1, (2, None)), source.size(0), b"bytes", -0.0),
    "layers": return_layers,
}

# Each forward that must not replay, with a part of the refusal.
REFUSED: dict[str, tuple[str, Callable[[Net, torch.Tensor], Any]]] = {
    "set": ("an object of the class set", lambda net, source: (net.lin(source), {1, 2})),
    "class of C": ("an object of the class deque", lambda net, source: (net.lin(source), collections.deque([1]))),
    "function": ("an object of the class function", lambda net, source: (net.lin(source), lambda: 1)),
    "layer": ("an object of the class Linear", lambda net, source: (net.lin(source), net.lin)),
    "mark with no state": ("an object of the class NoState", lambda net, source: (net.lin(source), NoState())),
    "list in itself": ("an object of the class list that holds itself", return_list_in_itself),
    "object of the program": ("the program holds", lambda net, source: (net.lin(source), net.config)),
    "object with the state of its class": ("the program holds", lambda net, source: (net.lin(source), SharedState())),
    "mark of a library": ("was there before the call", lambda net, source: (net.lin(source), dataclasses.MISSING)),
    "object of a library": (
        "was there before the call",
        lambda net, source: {"hidden": net.lin(source), "map": torch.distributions.identity_transform}),
    "dict of a class of torch": (
        "was there before the call", lambda net, source: Output(net.lin(source), torch.distributions.Normal.arg_constraints)),
    "list of a class of torch": ("was there before the call", lambda net, source: (net.lin(source), net.lin.__constants__)),
    "view of a detached tensor": ("different bases", return_view_of(torch.Tensor.detach, slice(None))),
    "view of the data": ("different bases", return_view_of(lambda hidden: hidden.data, slice(None))),
    "views of a tensor and of its data": ("different bases", return_view_of(lambda hidden: hidden.data, slice(1, None))),
    "text with an address": ("a text with the address", lambda net, source: (net.lin(source), f"{return_id}")),
    "no tensor": ("with no tensor", lambda net, source: (net.lin(source) is None, 1)),
    "dict of the program": ("the program holds", lambda net, source: (net.lin(source), net.options)),
    "list of the program": ("the program holds", lambda net, source: (net.lin(source), net.widths)),
    "list in a tuple of the program": ("the program holds", lambda net, source: (net.lin(source), net.pair)),
    "list of a default argument": ("the program holds", lambda net, source, rows=[1, 2]: (net.lin(source), rows)),
    "list of a memo": ("a memo with a result that can change", lambda net, source: (net.lin(source), make_rows())),
    "too many parts": (f"more than {MOST_PARTS} parts", lambda net, source: (net.lin(source), [0] * MOST_PARTS)),
    "weight": ("an object of tuple", lambda net, source: (net.lin(source), net.lin.weight)),
    "view of the weight": ("an object of tuple", lambda net, source: (net.lin(source), net.lin.weight[0])),
    "view of the argument": ("an object of tuple", lambda net, source: (net.lin(source), source[0])),
    "two objects of one value": ("no two of them are one view of one tensor", return_two_objects),
}

# Each forward whose constant is another one at each call.
CHANGING: dict[str, Callable[[Net, torch.Tensor], Any]] = {
    "clock": lambda net, source: (net.lin(source), time.perf_counter()),
    "random number": lambda net, source: (net.lin(source), random.random()),
    "counter": lambda net, source: (net.lin(source), next(COUNTER)),
    "element of the result": return_element,
    "id of a list that the forward makes": return_id,
    "hash of an object that the forward makes": lambda net, source: (net.lin(source), hash(Plain())),
    "text of an object that the forward makes": lambda net, source: (net.lin(source), repr(Plain())[-9:-1]),
    "format of an object that the forward makes": lambda net, source: (net.lin(source), f"{Plain()}"),
}


class Description:
    """Turns a result into nested tuples that compare by value, with a number for each object and each storage."""

    def __init__(self, source: torch.Tensor) -> None:
        """Start with the argument of the forward."""
        self.source = source
        self.objects: dict[int, int] = {}
        self.storages: dict[int, int] = {}

    def of(self, value: Any) -> Any:
        """The description of a value.  Linear in its parts and in the bytes of its tensors."""
        if isinstance(value, torch.Tensor):
            place = self.objects.setdefault(id(value), len(self.objects))
            storage = self.storages.setdefault(value.untyped_storage()._cdata, len(self.storages))
            base = None if value._base is None else (
                value._base.shape, self.objects.get(id(value._base)), torch._C._autograd._get_creation_meta(value))
            return (type(value), place, storage, value is self.source, value.dtype, value.shape, value.stride(), base,
                    value.requires_grad, value.contiguous().numpy().tobytes())
        if isinstance(value, tuple):
            return type(value), tuple(map(self.of, value))
        if isinstance(value, (NoState, types.FunctionType)):
            return type(value)
        if not isinstance(value, (list, dict, *OBJECTS)):
            return type(value), repr(value)
        if id(value) in self.objects:
            return self.objects[id(value)]
        self.objects[id(value)] = place = len(self.objects)
        return type(value), place, tuple((self.of(key), self.of(item)) for key, item in parts_of(value))


def parts_of(value: Any) -> list[tuple[Any, Any]]:
    """The positions, the items, the attributes and the slots of a container or of an object, each with its value."""
    parts = list(enumerate(value)) if isinstance(value, (tuple, list)) else []
    if isinstance(value, dict):
        parts += [(key, dict.__getitem__(value, key)) for key in value]
    if isinstance(value, SlottedOutput):
        parts += [("hidden", value.hidden), ("count", value.count)]
    # The __dict__ is a part of its own, so one that two objects share shows.
    return parts + ([("__dict__", vars(value))] if hasattr(value, "__dict__") else [])


def containers_of(value: Any) -> list[Any]:
    """Each list, each dict and each object of a result, one time.  Linear in its parts."""
    found: dict[int, Any] = {}
    pending = [value]
    while pending:
        part = pending.pop()
        if id(part) in found or not isinstance(part, (tuple, list, dict, *OBJECTS)):
            continue
        if not isinstance(part, tuple):
            found[id(part)] = part
        pending.extend(item for _, item in parts_of(part))
    return list(found.values())


class Run(NamedTuple):
    """What the calls of one model showed.

    Attributes:
        wrong: The calls whose result differs from the one of eager
        shared: The calls that gave a container of the call before
        replays: The calls that a replay answered up to the change, and after it
        refusal: The text of the refusal of the session
    """

    wrong: list[int]
    shared: list[int]
    replays: tuple[int, int]
    refusal: str


def run_calls(model: nn.Module, change: Callable[[], None] = lambda: None) -> Run:
    """Call a model with another source each time, and compare each result with the one of its own forward.

    change runs before the call CHANGE.
    """
    wrong, shared = [], []
    before: list[Any] = []
    replays = 0
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        for call in range(CALLS):
            if call == CHANGE:
                replays = ctx.replay_outcomes[ReplayOutcome.DONE]
                change()
            source = torch.rand(SIZE, SIZE)
            given = model(source)
            with ctx.unrecorded():
                if Description(source).of(given) != Description(source).of(type(model).forward(model, source)):
                    wrong.append(call)
            held = containers_of(given)
            if any(one is other for one in held for other in before):
                shared.append(call)
            before = held
            ctx.flush()
        return Run(wrong, shared, (replays, ctx.replay_outcomes[ReplayOutcome.DONE] - replays), str(ctx.replay_refusal))


def judge_built() -> list[str]:
    """Judge each forward of BUILT."""
    problems = []
    for name, compute in BUILT.items():
        run = run_calls(Net(compute))
        if run.wrong or run.shared:
            problems.append(f"{name}: the calls {run.wrong} differ from eager, and the calls {run.shared} give a "
                            f"container of the call before")
        if 0 in run.replays or run.refusal != "None":
            problems.append(f"{name}: {run.replays} calls replay, and the refusal is {run.refusal!r}")
    return problems


def judge_refused() -> list[str]:
    """Judge each forward of REFUSED."""
    problems = []
    for name, (text, compute) in REFUSED.items():
        run = run_calls(Net(compute))
        if run.wrong or run.replays != (0, 0) or text not in run.refusal:
            problems.append(f"{name}: the calls {run.wrong} differ from eager, {run.replays} calls replay, and the "
                            f"refusal is {run.refusal!r}, which must hold {text!r}")
    return problems


def judge_constants() -> list[str]:
    """Judge a constant and a constructor that the program changes one time, and each forward of CHANGING."""
    model, output = Net(BUILT["constants"]), Net(lambda net, source: CountedOutput(net.lin(source)))
    changes = {"changed constant": (model, lambda: setattr(model, "scale", 3.0)),
               "changed constructor": (output, lambda: setattr(CountedOutput, "__init__", start_with_two))}
    problems = []
    for name, (changed, change) in changes.items():
        run = run_calls(changed, change)
        if run.wrong or 0 in run.replays:
            problems.append(f"{name}: the calls {run.wrong} differ from eager, and {run.replays} calls replay")
    for name, compute in CHANGING.items():
        replays = run_calls(Net(compute)).replays
        if replays != (0, 0):
            problems.append(f"{name}: {replays} calls replay")
    return problems


def judge_compared() -> list[str]:
    """Compare one result with others that differ in one thing each, as a follow does."""
    first, second = torch.ones(SIZE), torch.zeros(SIZE)
    other_bits = first.clone()
    other_bits[0] = 2.0
    result = {"rows": [first, second], "constants": (1, 0.0, float("nan"), None)}
    others = {
        "the same": (True, {"rows": [first.clone(), second], "constants": (1, 0.0, float("nan"), None)}),
        "other bits": (False, {"rows": [other_bits, second], "constants": (1, 0.0, float("nan"), None)}),
        "one tensor in two places": (False, {"rows": [first, first], "constants": (1, 0.0, float("nan"), None)}),
        "a tuple for the list": (False, {"rows": (first, second), "constants": (1, 0.0, float("nan"), None)}),
        "another key": (False, {"row": [first, second], "constants": (1, 0.0, float("nan"), None)}),
        "another order": (False, {"constants": (1, 0.0, float("nan"), None), "rows": [first, second]}),
        "a bool for the number": (False, {"rows": [first, second], "constants": (True, 0.0, float("nan"), None)}),
        "another sign of the zero": (False, {"rows": [first, second], "constants": (1, -0.0, float("nan"), None)}),
        "another number": (False, {"rows": [first, second], "constants": (2, 0.0, float("nan"), None)}),
        "a class of the program": (False, Output(first)),
        "one tensor": (False, first),
    }
    taken = read_result(result)
    problems = [f"the compare with {name} gives {not wanted}" for name, (wanted, other) in others.items()
                if is_same_result(other, taken.form, taken.tensors) != wanted]
    pair = read_result((first, second))
    if is_same_result(Pair(first, second), pair.form, pair.tensors):
        problems.append("a named tuple is the same as a tuple")
    return problems


class Block(nn.Module):
    """One layer of attention and one of two linear steps."""

    def __init__(self, width: int) -> None:
        """Make the layers."""
        super().__init__()
        self.norm = nn.LayerNorm(width)
        self.mix = nn.Linear(width, 3 * width)
        self.rise = nn.Linear(width, 4 * width)
        self.fall = nn.Linear(4 * width, width)

    def forward(self, hidden: torch.Tensor) -> tuple[torch.Tensor, tuple[torch.Tensor, torch.Tensor]]:
        """The next hidden state, and the keys and the values."""
        query, key, value = self.mix(self.norm(hidden)).chunk(3, dim=-1)
        hidden = hidden + nn.functional.scaled_dot_product_attention(query, key, value, is_causal=True)
        return hidden + self.fall(nn.functional.gelu(self.rise(hidden))), (key, value)


class Decoder(nn.Module):
    """Some blocks, with a result as the one of a model of a library."""

    def __init__(self, width: int = SIZE, depth: int = 3) -> None:
        """Make the blocks."""
        super().__init__()
        self.blocks = nn.ModuleList(Block(width) for _ in range(depth))
        self.head = nn.Linear(width, 11)

    def forward(self, source: torch.Tensor) -> DecoderOutput:
        """The logits, each hidden state, and the keys and the values of each block."""
        hidden = source.unsqueeze(0)
        states, past = [hidden * 1.0], []
        for block in self.blocks:
            hidden, pair = block(hidden)
            states.append(hidden)
            past.append(pair)
        return DecoderOutput(self.head(hidden), hidden_states=tuple(states), past=past)


def judge_model() -> list[str]:
    """Judge the decoder."""
    run = run_calls(Decoder())
    if run == Run([], [], run.replays, "None") and 0 not in run.replays:
        return []
    return [f"the decoder gives {run}"]


CASES: dict[str, Callable[[], list[str]]] = {
    "built": judge_built,
    "refused": judge_refused,
    "constants": judge_constants,
    "compared": judge_compared,
    "model": judge_model,
}


def main(names: list[str]) -> int:
    """Run the named cases, or each case (run_cases)."""
    torch.set_num_threads(1)
    torch.manual_seed(1)
    return run_cases("test_result_forms", CASES, names)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

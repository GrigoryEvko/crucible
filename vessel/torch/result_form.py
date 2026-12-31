"""The form of what a forward returns: its tensors, and how a replay builds the same object around new ones.

A replay gives tensors and runs no Python of the forward.  Most models of a library
return more than one tensor: a tuple, a dict, or an output object.  read_result takes
such an object apart at the prepare.  Each tensor gets a place, each constant stays the
object that it is, and the containers become one expression of Python.  A replay calls
that expression with its tensors, so it pays for the new containers and for no walk.

What a form can hold:

    tensors         each one time.  A result that holds one tensor in two places
                    holds one object in both of them after a replay too
    constants       None, numbers, texts, the small types of torch, members of an enum,
                    and tuples of them.  The pins hold each value that the forward
                    read, so each call that a plan answers would give the same ones
    containers      a tuple, a list and a dict of exactly that class, a named tuple, and
                    a result class of torch, such as the one of Tensor.max
    objects         an object of a class of Python, such as a dataclass, or a subclass of
                    dict or OrderedDict.  Its state is its items, its __dict__ and its
                    slots, and the size of its class tells that no code of C holds more
                    of it.  A replay writes that state into a new object, as a copy does,
                    and it calls no constructor

A replay makes each container and each object anew for each call, as the forward does.
One that stands in two places of the result does so after a replay too.  The __dict__ of
an object is a container of its own, so two objects can share one, and an object that is
its own __dict__ is one after a replay too.

A new container is not the one that eager gives when that one was there before the call.
The caller asks the pins for the ones that the program holds
(ReplayPins.holds_container).  No walk finds the ones that a library holds, so the first
follow looks at them: an object that two eager forwards give was there before the second
one (ReplayPins.loose).
"""

from __future__ import annotations

import collections
import enum
import struct
import types
from collections.abc import Callable, Iterable
from typing import Any, NamedTuple

import torch

# The most parts of a form: tensors, constants and containers together.  A result with
# more parts is data and no structure, and the prepare compiles each part.
MOST_PARTS = 4096
# The deepest container of a form.  The compiler of Python has a limit of its own.
MOST_DEPTH = 32
# The classes of the constants.  An object of exactly one of them never changes.
_CONSTANT_CLASSES = frozenset({type(None), bool, int, float, complex, str, bytes, torch.dtype, torch.device,
                               torch.layout, torch.memory_format, torch.Size})
# The classes of C below an object whose state a form can hold, each before the ones above it.
_STATE_BASES = (collections.OrderedDict, dict, object)
# The flag of a class that no static memory of C holds (Py_TPFLAGS_HEAPTYPE of CPython).
_HEAP_TYPE = 1 << 9
# What a class of Python can hold under the name __dict__: the field of its objects, or nothing.
_KINDS_OF_DICT_FIELD = (types.GetSetDescriptorType, type(None))
# The bytes of one slot of an object, which is one pointer.
_SLOT_BYTES = struct.calcsize("P")
# The read and the write of an attribute that run no method of the class.
_READ, _WRITE = object.__getattribute__, object.__setattr__
# What the default repr of an object writes before its address.
_ADDRESS_MARK = " at 0x"
# The expression of a result that is one tensor alone.
_ONE_TENSOR = "t[0]"


class NoFormError(Exception):
    """A result that no replay can build.  The text names for a person what stands in the way."""


class ResultForm(NamedTuple):
    """The containers and the constants of one result, with no tensor of it, so a plan can keep it.

    Attributes:
        text: The expression of the containers over the tuple t of the tensors.  Each container has a name, n0, n1 and
            so on, which stands for it in a second place.  Two results with one text have the same containers, and
            tensors in the same places
        constants: The constants, the classes and the slots that the text names c0, c1 and so on
        tensor_count: The number of the tensors, each one time
    """

    text: str
    constants: tuple[Any, ...]
    tensor_count: int

    def is_same(self, other: ResultForm) -> bool:
        """True when two results have the same containers, the same constants, and tensors in the same places.  Linear
        in the constants."""
        return (self.text == other.text and len(self.constants) == len(other.constants)
                and all(map(_is_same_constant, self.constants, other.constants)))

    @property
    def is_one_tensor(self) -> bool:
        """True for a result that is one tensor alone, with no container."""
        return self.text == _ONE_TENSOR

    def compile_builder(self) -> Callable[[Any], Any] | None:
        """The function that builds the result from what a replay gives, or None when the result is one tensor alone.

        A replay gives one tensor as it is, and more of them in a tuple.  Linear in the parts.
        """
        if self.is_one_tensor:
            return None
        body = self.text.replace(_ONE_TENSOR, "t") if self.tensor_count == 1 else self.text
        names = {f"c{place}": constant for place, constant in enumerate(self.constants)}
        return eval(compile(f"lambda t: {body}", "<the form of a result>", "eval"),
                    {"__builtins__": {}, "new": tuple.__new__, "make": _make_object, **names})


class TakenResult(NamedTuple):
    """One result of a forward, taken apart by read_result.

    Attributes:
        form: Its containers and its constants
        tensors: Its tensors in the order of their places, each one time
        containers: Its lists, its dicts and its objects, and the __dict__ of each object
        loose: The containers with no tensor in any part.  A caller can keep them with no memory of a tensor
    """

    form: ResultForm
    tensors: tuple[torch.Tensor, ...]
    containers: tuple[Any, ...]
    loose: tuple[Any, ...]


def _is_named_tuple(value: Any) -> bool:
    """True for a named tuple that holds nothing but its items."""
    kind = type(value)
    return issubclass(kind, tuple) and hasattr(kind, "_fields") and not getattr(value, "__dict__", None)


def _is_constant(value: Any, depth: int = 0) -> bool:
    """True for a value that never changes: an object of a class of the constants, a member of an enum, or a tuple or a
    named tuple of such values.  Linear in the items."""
    kind = type(value)
    if kind is tuple or _is_named_tuple(value):
        return depth < MOST_DEPTH and all(_is_constant(item, depth + 1) for item in value)
    return kind in _CONSTANT_CLASSES or issubclass(kind, enum.Enum)


def _is_same_constant(left: Any, right: Any) -> bool:
    """True when two constants are one value of one class.  Two floats compare by their text, so a NaN equals itself and
    -0.0 is not 0.0.  Linear in the items of a tuple."""
    if left is right:
        return True
    kind = type(left)
    if kind is not type(right) or not _is_constant(left):
        return False
    if issubclass(kind, tuple):
        return len(left) == len(right) and all(map(_is_same_constant, left, right))
    return repr(left) == repr(right) if kind in (float, complex) else bool(left == right)


def _base_of_state(kind: type) -> type:
    """The class of C that holds the items of an object: OrderedDict, dict, or object for one with no items."""
    return next(base for base in _STATE_BASES if issubclass(kind, base))


def _shows_whole_state(kind: type, base: type, slot_count: int) -> bool:
    """True when the items, the __dict__ and the slots of an object of a class are its whole state.

    Each class above base must come from a class statement of Python: a class of C has a constructor of C or is no heap
    type, and it can hold fields that Python does not show.  Such fields also make the object larger than its items and
    its slots.  A class that puts another thing in the place of the field __dict__ hides the one of the object.  Linear
    in the classes.
    """
    is_of_python = all(owner in _STATE_BASES or (owner.__flags__ & _HEAP_TYPE
                                                 and type(vars(owner).get("__new__")) is not types.BuiltinFunctionType
                                                 and type(vars(owner).get("__dict__")) in _KINDS_OF_DICT_FIELD)
                       for owner in kind.__mro__)
    return (is_of_python and kind.__itemsize__ == 0
            and kind.__basicsize__ == base.__basicsize__ + slot_count * _SLOT_BYTES)


def _has_value(slot: types.MemberDescriptorType, holder: Any) -> bool:
    """True when a slot of an object holds a value."""
    try:
        slot.__get__(holder)
    except AttributeError:
        return False
    return True


def _make_object(base: type, kind: type, items: dict[Any, Any], attributes: dict[str, Any] | types.EllipsisType | None,
                 slots: dict[Any, Any]) -> Any:
    """A new object of a class with these items, this __dict__ and these slots.  base is the class of C that holds the
    items (_base_of_state).

    attributes becomes the __dict__ itself, so another object can share it.  An ellipsis there stands for the object
    itself, and None for a class with no __dict__.  The function runs no constructor and no method of the class.  Linear
    in the items and the slots.
    """
    made = base.__new__(kind)
    if items:
        for key, item in items.items():
            base.__setitem__(made, key, item)
    if slots:
        for slot, value in slots.items():
            slot.__set__(made, value)
    if attributes is not None:
        _WRITE(made, "__dict__", made if attributes is ... else attributes)
    return made


class _ResultReader:
    """Writes the expression of one result, and collects its parts."""

    def __init__(self) -> None:
        """Start with no part."""
        self.places: dict[int, int] = {}
        self.tensors: list[torch.Tensor] = []
        self.constants: list[Any] = []
        self.containers: list[Any] = []
        self.loose: list[Any] = []
        # The name of each container by its id, the ids of the ones that the walk is inside of, and the ids of the ones
        # with a tensor in a part.
        self.names: dict[int, str] = {}
        self.open: set[int] = set()
        self.holding: set[int] = set()
        self.part_count = 0
        # The places where the walk met a tensor or a container that holds one.
        self.tensor_uses = 0

    def name_constant(self, constant: Any) -> str:
        """The name that the expression uses for a constant or a class."""
        self.constants.append(constant)
        return f"c{len(self.constants) - 1}"

    def write(self, value: Any, depth: int = 0) -> str:
        """The expression of a value.  Linear in its parts.

        Raises:
            NoFormError: If a part of the value has no form
        """
        self.part_count += 1
        if self.part_count > MOST_PARTS or depth > MOST_DEPTH:
            raise NoFormError(f"an object of more than {MOST_PARTS} parts, or with containers deeper than {MOST_DEPTH}")
        kind = type(value)
        if issubclass(kind, torch.Tensor):
            place = self.places.setdefault(id(value), len(self.tensors))
            if place == len(self.tensors):
                self.tensors.append(value)
            self.tensor_uses += 1
            return f"t[{place}]"
        if kind is str and _ADDRESS_MARK in value:
            raise NoFormError("a text with the address of an object")
        if _is_constant(value):
            return self.name_constant(value)
        if id(value) in self.open:
            raise NoFormError(f"an object of the class {kind.__qualname__} that holds itself")
        if id(value) in self.names:
            self.tensor_uses += id(value) in self.holding
            return self.names[id(value)]
        name = self.names[id(value)] = f"n{len(self.names)}"
        self.open.add(id(value))
        uses = self.tensor_uses
        text = self.write_container(value, depth)
        self.open.remove(id(value))
        if self.tensor_uses != uses:
            self.holding.add(id(value))
        elif not issubclass(kind, tuple):
            self.loose.append(value)
        return f"({name} := {text})"

    def write_container(self, value: Any, depth: int) -> str:
        """The expression of a container or of an object, with no name.

        Raises:
            NoFormError: If a part of it has no form
        """
        kind = type(value)
        if issubclass(kind, tuple):
            return self.write_tuple(value, depth)
        self.containers.append(value)
        if kind is list:
            return "[" + ", ".join(self.write(item, depth + 1) for item in value) + "]"
        return self.write_pairs(value.items(), depth) if kind is dict else self.write_object(value, depth)

    def write_pairs(self, pairs: Iterable[tuple[Any, Any]], depth: int) -> str:
        """The expression of a dict of some pairs of a key and a value, in their order.

        Raises:
            NoFormError: If a key is no constant and no slot
        """
        texts = []
        for key, item in pairs:
            if not _is_constant(key) and type(key) is not types.MemberDescriptorType:
                raise NoFormError("a dict with a key that is no constant")
            texts.append(f"{self.name_constant(key)}: {self.write(item, depth + 1)}")
        return "{" + ", ".join(texts) + "}"

    def write_object(self, value: Any, depth: int) -> str:
        """The expression of an object of a class of Python (_make_object).

        A module is code of the program, and an object with no state can be a mark that the program compares.

        Raises:
            NoFormError: If the object can have a state that the expression does not hold, or none at all
        """
        kind = type(value)
        base = _base_of_state(kind)
        slots = [slot for owner in kind.__mro__ for slot in vars(owner).values()
                 if type(slot) is types.MemberDescriptorType]
        has_attributes = kind.__dictoffset__ != 0
        if (not _shows_whole_state(kind, base, len(slots)) or issubclass(kind, torch.nn.Module)
                or not (slots or has_attributes or base is not object)):
            raise NoFormError(f"an object of the class {kind.__qualname__}")
        items = self.write_pairs(() if base is object else base.items(value), depth)
        own = _READ(value, "__dict__") if has_attributes else None
        attributes = "..." if own is value else self.write(own, depth + 1)
        held = self.write_pairs([(slot, slot.__get__(value)) for slot in slots if _has_value(slot, value)], depth)
        return f"make({self.name_constant(base)}, {self.name_constant(kind)}, {items}, {attributes}, {held})"

    def write_tuple(self, value: tuple[Any, ...], depth: int) -> str:
        """The expression of a tuple of any class.

        Raises:
            NoFormError: If its class is no named tuple and no result class of torch, or if it has attributes
        """
        kind = type(value)
        items = "(" + "".join(f"{self.write(item, depth + 1)}, " for item in value) + ")"
        if kind is tuple:
            return items
        if getattr(torch.return_types, kind.__name__, None) is kind:
            return f"{self.name_constant(kind)}({items})"
        if not _is_named_tuple(value):
            raise NoFormError(f"an object of the class {kind.__qualname__}")
        # The constructor of a subclass can take other arguments than the fields.
        return f"new({self.name_constant(kind)}, {items})"


def read_result(result: Any) -> TakenResult:
    """Take what a forward returned apart into its form and its tensors.  Linear in its parts.

    Raises:
        NoFormError: If a replay cannot build the object, or if it holds no tensor
    """
    reader = _ResultReader()
    text = reader.write(result)
    if not reader.tensors:
        raise NoFormError(f"an object of the class {type(result).__qualname__} with no tensor")
    return TakenResult(ResultForm(text, tuple(reader.constants), len(reader.tensors)), tuple(reader.tensors),
                       tuple(reader.containers), tuple(reader.loose))

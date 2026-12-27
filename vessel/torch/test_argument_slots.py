#!/usr/bin/env python3
"""Each argument of an op leaves a trace in the record, so two ops that differ in one argument have two content hashes.

The content hash of a region is its key in the store.  An argument with no
trace in the record would give two programs one key.  The kind of an argument
is its type in the schema, and this test goes over the kinds and not over a
list of ops:

    kinds       the kind of each argument of each ATen operator of the
                dispatcher has a case in KINDS, so a new kind of PyTorch fails
                here.  The build asks the same of the C++ type of each argument
                of each unboxed kernel (argument_kind_of of record_kernel.h)
    traces      for each kind, an operator of the test takes one argument of
                the kind.  Two calls with two values of the kind give two guard
                words, under CrucibleNative through the boxed fallback and under
                CrucibleMode.  The content hash folds the guard word of each op,
                so one loop with each call of the test replaces a loop for each
                call
    data        a float and a Scalar are data: two values give one guard word,
                because a replay binds the value.  A value that no slot can
                bind, such as a complex number, gives a guard word of its own
    paths       CrucibleNative and CrucibleMode give the same guard words
    aten        two calls of an operator of ATen that differ in one argument
                give two content hashes.  The native session records them through
                its unboxed kernels: gelu with none and tanh, div with floor and
                trunc, clamp with a tensor min and with a tensor max, and one
                operator for each other rule.  Two calls that differ only in a
                fact of a storage do so too: resize_ of a tensor whose storage
                has room or not, and set_ with one of two storages.  So do two
                calls of sum on two views of one matrix

Usage:
    python test_argument_slots.py

Exit 0 when each check passes, 1 otherwise.
"""

from __future__ import annotations

import sys
import tempfile
from pathlib import Path
from typing import Any, Callable, NamedTuple

# A caller starts this file by its path, so the vessel directory is not always
# on the import path.
sys.path.insert(0, str(Path(__file__).resolve().parent))

import torch  # noqa: E402

from crucible_native import CrucibleNative  # noqa: E402
from test_mode_entries import MAX_ITERATIONS, Rule, entry_fields, region_of  # noqa: E402
from test_record_coverage import schema_hash  # noqa: E402


class Kind(NamedTuple):
    """One kind of an argument: its type in a schema, and values that must each give a guard word of its own.

    data holds values that must share the guard word of one of the values,
    because a replay binds them.  An empty text of a type marks a kind that a
    Python caller cannot give to an operator of the test.
    """

    schema: str
    values: tuple[Any, ...] = ()
    data: tuple[Any, ...] = ()


FIRST, SECOND = torch.ones(3), torch.ones(4)
INDEX, MASK = torch.tensor([0, 1]), torch.tensor([[0], [1]])

# The kinds of the arguments, by the name of the type of the schema.  A kind
# with a question mark is an optional, and its values start with None.  A list
# has its element in brackets.
KINDS: dict[str, Kind] = {
    "TensorType": Kind("Tensor", (FIRST, SECOND)),
    "TensorType?": Kind("Tensor?", (None, FIRST, SECOND)),
    "[TensorType]": Kind("Tensor[]", ([FIRST, SECOND], [SECOND, FIRST], [FIRST], [])),
    # The place of a None in a list is a part of the call.
    "[TensorType?]": Kind("Tensor?[]", ([None, INDEX], [INDEX, None], [None, None, INDEX], [INDEX])),
    "BoolType": Kind("bool", (False, True)),
    "BoolType?": Kind("bool?", (None, False, True)),
    "[BoolType]": Kind("bool[3]", ([True, False, False], [False, True, False], [False, False, False])),
    "IntType": Kind("int", (1, 2)),
    "IntType?": Kind("int?", (None, 0, 1)),
    "[IntType]": Kind("int[]", ([1, 2], [2, 1], [1], [])),
    "[IntType]?": Kind("int[]?", (None, [], [0], [1])),
    "SymIntType": Kind("SymInt", (1, 2)),
    "SymIntType?": Kind("SymInt?", (None, 0, 1)),
    "[SymIntType]": Kind("SymInt[]", ([1, 2], [2, 1], [1], [])),
    "[SymIntType]?": Kind("SymInt[]?", (None, [], [0], [1])),
    "FloatType": Kind("float", (0.5,), (0.5, 1.5)),
    "FloatType?": Kind("float?", (None, 0.5), (0.5, 1.5)),
    "[FloatType]?": Kind("float[]?", (None, [], [0.5], [0.5, 1.5]), ([0.5], [1.5])),
    # The type of a number is structural, and its value is data.  No slot
    # binds a complex number or an integer past the range of a signed one.
    "NumberType": Kind("Scalar", (1, 1.0, True, 1 + 2j, 1 + 3j, 2 + 2j, 2**63, 2**63 + 1), (1, 2)),
    "NumberType?": Kind("Scalar?", (None, 1, 1.0, 1 + 2j), (1, 2)),
    "[NumberType]": Kind("Scalar[]", ([1, 1.0], [1.0, 1], [1], [1 + 2j], [2 + 2j]), ([1, 2.0], [2, 1.0])),
    "ScalarTypeType": Kind("ScalarType", (torch.float32, torch.float64)),
    "ScalarTypeType?": Kind("ScalarType?", (None, torch.float32, torch.float64)),
    "LayoutType": Kind("Layout", (torch.strided, torch.sparse_coo)),
    "LayoutType?": Kind("Layout?", (None, torch.strided, torch.sparse_coo)),
    "MemoryFormatType": Kind("MemoryFormat", (torch.contiguous_format, torch.channels_last)),
    "MemoryFormatType?": Kind("MemoryFormat?", (None, torch.contiguous_format, torch.channels_last)),
    # Texts past the seven bytes of a slot differ too, at their end and in
    # their length.
    "StringType": Kind("str", ("none", "tanh", "", "sevenab", "eightabc", "eightabd", "eightabcd")),
    "StringType?": Kind("str?", (None, "", "floor", "trunc", "backward", "backwars")),
    "DeviceObjType": Kind("Device", (torch.device("cpu"), torch.device("cpu", 0), torch.device("meta"),
                                     torch.device("cuda", 1), torch.device("cuda", 0))),
    "DeviceObjType?": Kind("Device?", (None, torch.device("cpu"), torch.device("meta"))),
    # The record cannot tell two generators apart, so it only holds that one
    # is there.  The prepare of a replay refuses such an op.
    "GeneratorType?": Kind("Generator?", (None, torch.Generator())),
    "StorageType": Kind(""),
    "StreamObjType": Kind(""),
    "[ClassType]": Kind(""),
}


def copy_of(source: torch.Tensor, _value: Any) -> torch.Tensor:
    """The CPU kernel of each operator of the test: a copy of the source, which reads no argument."""
    return source.clone()


def pair_of(source: torch.Tensor, _first: torch.Tensor | None, _second: torch.Tensor | None) -> torch.Tensor:
    """The CPU kernel of the operator with two optional tensors."""
    return source.clone()


# One operator for each kind, outside of the table of aten_op_table.h, so the
# native session records it through the boxed fallback.  The library lives for
# the process.
LIBRARY = torch.library.Library("crucible_kinds", "DEF")
OPERATORS: dict[str, Callable[..., torch.Tensor]] = {}
for number, (kind_name, kind) in enumerate(KINDS.items()):
    if kind.schema:
        LIBRARY.define(f"kind{number}(Tensor source, {kind.schema} value) -> Tensor")
        LIBRARY.impl(f"kind{number}", copy_of, "CPU")
        OPERATORS[kind_name] = getattr(torch.ops.crucible_kinds, f"kind{number}").default
LIBRARY.define("pair(Tensor source, Tensor? first, Tensor? second) -> Tensor")
LIBRARY.impl("pair", pair_of, "CPU")
PAIR = torch.ops.crucible_kinds.pair.default


def aten_calls() -> dict[str, tuple[Callable[[], Any], ...]]:
    """Calls of operators of ATen, each of which must give a content hash of its own among the calls of its name."""
    aten = torch.ops.aten
    source, other = torch.arange(6.0).reshape(2, 3) + 1.0, torch.full((2, 3), 2.0)
    complex_source = torch.ones(2, 3, dtype=torch.complex64)
    signal, kernel, bias = torch.ones(1, 1, 4), torch.ones(1, 1, 2), torch.ones(1)

    def backward_of(mask: list[bool]) -> Callable[[], Any]:
        return lambda: aten.convolution_backward.default(torch.ones(1, 1, 3), signal, kernel, [1], [1], [0], [1], False,
                                                         [0], 1, mask)

    def grow_of(heads: list[torch.Tensor]) -> Callable[[], Any]:
        """Grow the next head, whose storage has room or not, to six elements."""
        rest = iter(heads)
        return lambda: aten.resize_.default(next(rest), [6])

    def take_of(owner: int) -> Callable[[], Any]:
        """Read the next two tensors, and give their sum the storage of the one at owner.

        No later step reads the two again, so only the result names the storage.
        """
        rest = iter([(torch.ones(3), torch.ones(3)) for _ in range(MAX_ITERATIONS)])

        def take() -> Any:
            """Run one step."""
            pair = next(rest)
            return aten.set_.source_Storage_storage_offset(aten.add.Tensor(*pair), pair[owner].untyped_storage(), 0,
                                                           [3], [1])

        return take

    # Heads of a matrix, vectors with an offset or a step, and an expanded number, whose extents, strides and offsets have
    # equal products with small numbers.
    table = torch.arange(1.0, 129.0).reshape(8, 16)
    row = table.reshape(-1)
    views = (table[:2, :1], table[:4, :2], table[:6, :3], row[1:18], row[2:36], row[:9], row[:36:2],
             torch.ones(()).expand(2, 1), torch.ones(()).expand(4, 2))

    return {
        "sum": tuple(lambda view=view: aten.sum.default(view) for view in views),
        "resize_": (grow_of([torch.ones(2) for _ in range(MAX_ITERATIONS)]),
                    grow_of([torch.ones(8)[:2] for _ in range(MAX_ITERATIONS)])),
        "set_": (take_of(0), take_of(1)),
        "gelu": (lambda: aten.gelu.default(source, approximate="none"),
                 lambda: aten.gelu.default(source, approximate="tanh")),
        "div": (lambda: aten.div.Tensor_mode(source, other, rounding_mode="floor"),
                lambda: aten.div.Tensor_mode(source, other, rounding_mode="trunc"),
                lambda: aten.div.Tensor_mode(source, other, rounding_mode=None)),
        "clamp": (lambda: aten.clamp.Tensor(source, other, None), lambda: aten.clamp.Tensor(source, None, other)),
        "index": (lambda: aten.index.Tensor(source, [None, INDEX]), lambda: aten.index.Tensor(source, [INDEX]),
                  lambda: aten.index.Tensor(source, [INDEX, None])),
        "add": (lambda: aten.add.Tensor(complex_source, complex_source, alpha=1 + 2j),
                lambda: aten.add.Tensor(complex_source, complex_source, alpha=1 + 3j)),
        "native_dropout": (lambda: aten.bernoulli.default(source * 0.1),
                           lambda: aten.bernoulli.default(source * 0.1, generator=torch.Generator())),
        "convolution_backward": tuple(map(backward_of, ([True, False, False], [False, True, False]))),
        "layer_norm": (lambda: aten.native_layer_norm.default(source, [3], other[0], None, 1e-5),
                       lambda: aten.native_layer_norm.default(source, [3], None, other[0], 1e-5)),
        "bias": (lambda: aten.conv1d.default(signal, kernel, None), lambda: aten.conv1d.default(signal, kernel, bias)),
    }


def native_hash(step: Callable[[], Any]) -> int | None:
    """The content hash of the region of a loop of step under CrucibleNative, or None when no region replays."""
    with CrucibleNative() as ctx, torch.no_grad():
        for _ in range(MAX_ITERATIONS):
            step()
            ctx.flush()
            if ctx.is_compiled():
                return ctx.active_content_hash()
    return None


def call_each() -> None:
    """Call the operator of each kind with each of its values, and the operator with two optional tensors."""
    source = torch.arange(6.0).reshape(2, 3)
    for name, operator in OPERATORS.items():
        for value in (*KINDS[name].values, *KINDS[name].data):
            operator(source, value)
    PAIR(source, FIRST, None)
    PAIR(source, None, FIRST)


def guard_words(session: str, directory: Path) -> dict[int, set[int]]:
    """Return the guard words of the calls of call_each under a session of region_of, by the schema hash of the op.

    Raises:
        RuntimeError: If no region of the loop replays
    """
    with torch.no_grad():
        region = region_of(session, Rule("each kind", call_each), directory, "kinds")
    if region is None:
        raise RuntimeError(f"the loop of each kind does not replay under the {session} session")
    words: dict[int, set[int]] = {}
    for op in region.top_ops():
        fields = entry_fields(op)
        words.setdefault(fields["schema hash"], set()).add(fields["guard word"])
    return words


def kind_of(argument_type: Any) -> str:
    """The name of the kind of an argument in KINDS."""
    suffix = ""
    if argument_type.kind() == "OptionalType":
        argument_type, suffix = argument_type.getElementType(), "?"
    if argument_type.kind() != "ListType":
        return argument_type.kind() + suffix
    element = argument_type.getElementType()
    inner = element.getElementType().kind() + "?" if element.kind() == "OptionalType" else element.kind()
    return f"[{inner}]{suffix}"


def check_kinds() -> list[str]:
    """Each kind of an argument of an ATen operator has a case, and each case is a kind of ATen."""
    found: dict[str, str] = {}
    for name in torch._C._dispatch_get_all_op_names():
        if name.startswith("aten::"):
            base, _, overload = name.partition(".")
            for argument in torch._C._get_schema(base, overload).arguments:
                found.setdefault(kind_of(argument.real_type), name)
    problems = [f"kinds: no case for {kind}, such as in {name}" for kind, name in sorted(found.items())
                if kind not in KINDS]
    problems += [f"kinds: no ATen operator has an argument of the kind {kind}" for kind in KINDS if kind not in found]
    return problems


def check_values() -> list[str]:
    """Two values of a kind give two guard words, two values of data give one, and the two sessions agree.

    So the calls of a kind give as many guard words as the kind has values:
    each value of its data shares the word of one of them.
    """
    with tempfile.TemporaryDirectory(prefix="crucible-argument-slots-") as scratch:
        words = {session: guard_words(session, Path(scratch)) for session in ("native", "mode")}
    expected = {name: (schema_hash(OPERATORS[name]._schema.name), len(KINDS[name].values)) for name in OPERATORS}
    expected["two optional tensors"] = (schema_hash(PAIR._schema.name), 2)
    problems = []
    for name, (op_hash, count) in expected.items():
        for session, found in words.items():
            if len(found.get(op_hash, ())) != count:
                problems.append(f"traces: the calls of {name} give {len(found.get(op_hash, ()))} guard words under the "
                                f"{session} session, not {count}")
        if words["native"].get(op_hash) != words["mode"].get(op_hash):
            problems.append(f"paths: the calls of {name} give other guard words under the two sessions")
    return problems


def check_aten() -> list[str]:
    """Each call of an operator of ATen has a hash of its own among the calls of its name, on the unboxed path."""
    problems = []
    for name, steps in aten_calls().items():
        hashes = [native_hash(step) for step in steps]
        if None in hashes or len(set(hashes)) != len(hashes):
            problems.append(f"aten: the calls of {name} give the hashes {hashes}")
    return problems


def main() -> int:
    """Run each check and report."""
    problems = check_kinds() + check_values() + check_aten()
    for line in problems:
        print(f"  FAIL: {line}")
    if problems:
        return 1
    print(f"test_argument_slots: each value of {len(OPERATORS)} kinds of arguments leaves a trace")
    return 0


if __name__ == "__main__":
    sys.exit(main())

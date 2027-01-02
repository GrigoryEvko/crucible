"""Crucible TorchDispatchMode — MVP PROOF-OF-CONCEPT. COMPLETE BULLSHIT.

WARNING: This is a throwaway prototype. It uses TorchDispatchMode (Python-level
dispatch) instead of the real C++ DispatchKey::Crucible. Known problems:

  - The C entry of this mode takes no module scope, so no op of this mode
    has a scope hash.  The native vessel keeps the scope of each op.
  - No autograd hooks at all — we don't track which backward op corresponds
    to which forward op. The grad_fn_hash field exists but is never correlated.
  - In-place ops and views share data_ptr, producing wrong edges downstream.
  - Python dispatch overhead is ~10μs/op. Real Crucible is ~5ns/op via C++.
  - No compiled mode, no shadow handles, no replay — just recording.
  - The mode does not see the ops that a kernel calls through the
    dispatcher, which the native vessel records as nested ops.  The entry of
    each op that the mode sees is the entry of the native vessel
    (test_mode_entries.py).

The REAL implementation uses DispatchKey::Crucible in c10 (see patches/).
This file exists ONLY for recording traces to feed the visualization pipeline.
The .crtrace file comes from the C++ encoder of vessel_api.cpp, which is the
one writer of the format.

Usage:
    from crucible_mode import CrucibleMode

    with CrucibleMode() as mode:
        train_step(model, x)
        mode.export_trace("trace.crtrace")
"""

import ctypes
import struct
import sys
from typing import NamedTuple

import torch
from torch.utils._python_dispatch import TorchDispatchMode

from crucible_native import (
    CrucibleMeta,
    CrucibleModeOpArgs,
    CrucibleSchemaPlan,
    DispatchAction,
    DispatchLimit,
    DispatchStatus,
    OpTrait,
    SchemaNameResult,
    _DispatchLib,
    _VesselLib as _NativeVesselLib,
    check_handle_status,
    is_gil_enabled,
)


# ─── ctypes bindings ────────────────────────────────────────────────

class _VesselLib(_NativeVesselLib):
    """The vessel wrapper of crucible_native with the names of the ops of this mode.

    The wrapper of crucible_native loads the library once its layout is the
    layout of its build, it declares each entry from its line of the layout
    table, and it checks the handle status of each entry that takes the handle
    of the Vigil.  The mode calls the other entries through _lib, which holds
    only the entries of the table.
    """

    def plan_schema(self, h: int, name: bytes) -> CrucibleSchemaPlan:
        """The plan of the schema of the op NAME in one call (crucible_plan_schema).

        The plan holds the schema hash of the name, the code of the
        registration of the name in the tables of the process, and the bit
        set of the positions that the list of the vessel makes structural.

        Raises:
            CrucibleHandleError: If the library refuses the handle
        """
        plan = CrucibleSchemaPlan(name=name)
        check_handle_status(self._lib.crucible_plan_schema(h, ctypes.byref(plan)), "crucible_plan_schema")
        return plan


# ─── The record of a Python number ──────────────────────────────────
#
# The dispatch library fills the record of each tensor (fill_meta of
# record_kernel.h).  This mode fills only the record of a Python number
# (_fill_number_meta), which lives on the host in the strided layout.

# The crucible ordinals of the host device and of the strided layout
# (crucible::DeviceType::CPU and crucible::Layout::Strided of Types.h).
_CPU_DEVICE_ORDINAL = 0
_STRIDED_LAYOUT_ORDINAL = 0

# The byte of an element type that crucible does not name.  No enumerator of
# crucible::ScalarType has this value, so the trust ladder of the C ABI
# refuses the operation, as the decoders of the native vessel refuse it.
_UNNAMED_ORDINAL = 127


# ─── Scalar encoding ───────────────────────────────────────────────

_FNV_OFFSET = 0xCBF29CE484222325


def _fnv1a(s: bytes) -> int:
    """FNV-1a 64-bit fold, the fnv1a_text of vessel/torch/entry_slots.h."""
    h = _FNV_OFFSET
    for b in s:
        h ^= b
        h = (h * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return h


def _schema_hash(name: bytes) -> int:
    """Return the schema hash of an op name, as schema_hash_of_name of vessel/torch/entry_slots.h gives it.

    The fold zero is the sentinel of no schema, so it maps to the fold of the empty text.  crucible_hash_string of
    vessel_api.cpp gives the same value.
    """
    fold = _fnv1a(name)
    return fold if fold != 0 else _FNV_OFFSET


# ─── The arguments of an op ────────────────────────────────────────
#
# The native fallback reads the boxed stack of an op (extract_inputs of
# vessel/torch/crucible_fallback.cpp), and this mode reads the args and the
# kwargs that PyTorch gives __torch_dispatch__.  PyTorch makes those from the
# same stack, with two changes: it leaves out each trailing positional
# argument and each kwarg-only argument at its default value, and it gives a
# dtype, a layout and a memory format as Python objects, which the stack holds
# as integers.  So the mode walks the arguments of the schema in their order,
# takes the default of each argument that PyTorch left out, and pushes the
# slots that extract_inputs pushes for the boxed value.  The rules of
# extract_inputs, for the value of each argument:
#
#   None                      one absent slot with the position of the argument
#                             (_absent_slot), also for an undefined tensor,
#                             which PyTorch gives as None
#   a tensor                  one input record
#   a Python number in a      one input record of rank zero: PyTorch wraps the
#   tensor position           number into a tensor before the dispatch
#   a list of tensors, also   one input record for each tensor, and one absent
#   of optional tensors       slot for each None, with its index too
#   int, SymInt               one INT slot
#   float                     one FLOAT slot
#   bool                      one BOOL slot
#   Scalar                    one slot with the tag of its Python type
#   int[], SymInt[]           one INT slot for each element
#   float[]                   one FLOAT slot for each element
#   bool[n]                   one BOOL slot for each element
#   Scalar[]                  one slot for each element, as for a Scalar
#   ScalarType, Layout,       one INT slot with the c10 ordinal
#   MemoryFormat
#   str                       one INT slot with the text, or an opaque slot for
#                             a text of more than seven bytes (_push_text)
#   Device                    one INT slot with the type and the index
#   each other value          one opaque slot (_opaque_slot): a complex number,
#                             a symbolic number, a Generator, a Storage, a
#                             Stream
#
# So each argument gives an input or a slot, and no argument leaves the entry
# with no trace.  The values of the slots are those of entry_slots.h (the slots
# of an argument with no plain value).
#
# These rules are a second statement of extract_inputs.  test_mode_entries.py
# records one op for each rule under this mode and under CrucibleNative, and
# it compares the two entries, so it keeps the two statements equal.  The rule
# of an undefined tensor has no case: a Python caller cannot give an op one,
# and only a kernel of PyTorch can.

# The tags of a scalar slot, as ScalarType2 of crucible/TraceRing.h numbers
# them, and the roles of a slot, as ScalarRole of crucible/Types.h numbers them.
TAG_INT, TAG_FLOAT, TAG_BOOL, TAG_NONE = 0, 1, 2, 3
ROLE_STRUCTURAL, ROLE_DATA = 0, 1

# The positions of the arguments of a schema that the native paths give a
# role (kMaxSchemaArguments of vessel/torch/entry_slots.h).  An argument at a
# later position is structural.
MAX_SCHEMA_ARGUMENTS = 32

# The kinds of an argument of a schema, one for each row of the rules above
# that reads the type of the argument.
(_KIND_TENSOR, _KIND_TENSOR_LIST, _KIND_INT, _KIND_FLOAT, _KIND_BOOL, _KIND_NUMBER, _KIND_INT_LIST, _KIND_FLOAT_LIST,
 _KIND_BOOL_LIST, _KIND_NUMBER_LIST, _KIND_DTYPE, _KIND_LAYOUT, _KIND_MEMORY_FORMAT, _KIND_TEXT, _KIND_DEVICE,
 _KIND_OTHER) = range(16)

# The kind of each type of a schema, by the name of its kind.  The kind of an
# optional is the kind of its payload.
_KIND_OF_TYPE = {
    "TensorType": _KIND_TENSOR,
    "IntType": _KIND_INT,
    "SymIntType": _KIND_INT,
    "FloatType": _KIND_FLOAT,
    "BoolType": _KIND_BOOL,
    "NumberType": _KIND_NUMBER,
    "ScalarTypeType": _KIND_DTYPE,
    "LayoutType": _KIND_LAYOUT,
    "MemoryFormatType": _KIND_MEMORY_FORMAT,
    "StringType": _KIND_TEXT,
    "DeviceObjType": _KIND_DEVICE,
}

# The kind of a list, by the name of the kind of its element.  A list of
# optional tensors is a list of tensors that can hold None.
_KIND_OF_LIST = {
    "TensorType": _KIND_TENSOR_LIST,
    "IntType": _KIND_INT_LIST,
    "SymIntType": _KIND_INT_LIST,
    "FloatType": _KIND_FLOAT_LIST,
    "BoolType": _KIND_BOOL_LIST,
    "NumberType": _KIND_NUMBER_LIST,
}

# The kinds of an opaque slot (OpaqueKind of vessel/torch/entry_slots.h).
(_OPAQUE_TEXT, _OPAQUE_COMPLEX, _OPAQUE_SYMBOLIC, _OPAQUE_UNSIGNED, _OPAQUE_GENERATOR, _OPAQUE_STORAGE, _OPAQUE_STREAM,
 _OPAQUE_OTHER) = range(1, 9)

# The most bytes of a text that a slot holds (kMaxSlotText of
# vessel/torch/entry_slots.h).
_MAX_SLOT_TEXT = 7

# The c10 ordinal of each type of a device (c10::DeviceType of
# torch/headeronly/core/DeviceType.h), by the name that torch.device gives.
_C10_DEVICE_ORDINALS = {
    name: ordinal for ordinal, name in enumerate(
        ("cpu", "cuda", "mkldnn", "opengl", "opencl", "ideep", "hip", "fpga", "maia", "xla", "vulkan", "metal", "xpu",
         "mps", "meta", "hpu", "ve", "lazy", "ipu", "mtia", "privateuseone"))
}

# The position of a kwarg-only argument in the walk: past each args tuple, so
# the walk reads its value from the kwargs.
_KWARG_ONLY = sys.maxsize

# The c10 ordinal of each element type (c10::ScalarType of
# torch/headeronly/core/ScalarType.h), which the boxed stack holds for an
# argument of the type ScalarType.  These differ from the crucible ordinals of
# crucible::ScalarType, which name only the element types of a tensor that
# crucible reads.  test_mode_entries.py compares each row with torch.ops.prim.dtype.
_C10_DTYPE_ORDINALS = {
    getattr(torch, name): ordinal for name, ordinal in (
        ("uint8", 0), ("int8", 1), ("int16", 2), ("int32", 3), ("int64", 4), ("float16", 5), ("float32", 6),
        ("float64", 7), ("complex32", 8), ("complex64", 9), ("complex128", 10), ("bool", 11), ("qint8", 12),
        ("quint8", 13), ("qint32", 14), ("bfloat16", 15), ("quint4x2", 16), ("quint2x4", 17), ("bits1x8", 18),
        ("bits2x4", 19), ("bits4x2", 20), ("bits8", 21), ("bits16", 22), ("float8_e5m2", 23),
        ("float8_e4m3fn", 24), ("float8_e5m2fnuz", 25), ("float8_e4m3fnuz", 26), ("uint16", 27), ("uint32", 28),
        ("uint64", 29), ("uint1", 30), ("uint2", 31), ("uint3", 32), ("uint4", 33), ("uint5", 34), ("uint6", 35),
        ("uint7", 36), ("int1", 37), ("int2", 38), ("int3", 39), ("int4", 40), ("int5", 41), ("int6", 42),
        ("int7", 43), ("float8_e8m0fnu", 44), ("float4_e2m1fn_x2", 45), ("bcomplex32", 46),
        ("float8_e5m3fnu", 47))
    if hasattr(torch, name)
}

# The c10 ordinal of each layout (c10::Layout of
# torch/headeronly/core/Layout.h) and of each memory format (c10::MemoryFormat
# of torch/headeronly/core/MemoryFormat.h).  legacy_contiguous_format is the
# object of contiguous_format.
_C10_LAYOUT_ORDINALS = {
    getattr(torch, name): ordinal for name, ordinal in (
        ("strided", 0), ("sparse_coo", 1), ("sparse_csr", 2), ("_mkldnn", 3), ("sparse_csc", 4),
        ("sparse_bsr", 5), ("sparse_bsc", 6), ("jagged", 7))
    if hasattr(torch, name)
}
_C10_MEMORY_FORMAT_ORDINALS = {
    torch.contiguous_format: 0,
    torch.preserve_format: 1,
    torch.channels_last: 2,
    torch.channels_last_3d: 3,
}

# The crucible ordinal of the element type of a tensor that PyTorch wraps a
# Python number into: a double, a long, a bool or a complex double.
_WRAPPED_DTYPE = {float: 7, int: 4, bool: 11, complex: 10}
# The bytes of the storage of such a tensor.
_WRAPPED_NBYTES = {float: 8, int: 8, bool: 1, complex: 16}

_DOUBLE = struct.Struct("<d")
_INT64 = struct.Struct("<q")


def _is_data_type(argument_type) -> bool:
    """True for a schema type whose slots are data.

    The type Scalar or float, an optional of one, or a list of one, is data
    (ScalarRole of crucible/Types.h), unless crucible_is_structural_scalar
    names the argument.  The rule is data_arguments_of of
    vessel/torch/crucible_fallback.cpp: it reads the type of the schema, and
    no value.
    """
    if argument_type.kind() == "OptionalType":
        argument_type = argument_type.getElementType()
    if argument_type.kind() == "ListType":
        argument_type = argument_type.getElementType()
    return argument_type.kind() in ("NumberType", "FloatType")


def _kind_of(argument_type) -> int:
    """Return the kind of a type of a schema.  An optional has the kind of its payload."""
    if argument_type.kind() == "OptionalType":
        argument_type = argument_type.getElementType()
    if argument_type.kind() != "ListType":
        return _KIND_OF_TYPE.get(argument_type.kind(), _KIND_OTHER)
    element = argument_type.getElementType()
    if element.kind() == "OptionalType":
        element = element.getElementType()
    return _KIND_OF_LIST.get(element.kind(), _KIND_OTHER)


class _Slots:
    """The scalar slots of one op, in the order of its arguments: a value, a tag and a role for each.

    Each method pushes the slot that extract_inputs pushes for the same value
    (entry_slots.h, the slots of an argument with no plain value).
    """

    __slots__ = ("values", "tags", "roles")

    def __init__(self) -> None:
        """Make the slots of an op with no argument yet."""
        self.values: list[int] = []
        self.tags: list[int] = []
        self.roles: list[int] = []

    def push(self, value: int, tag: int, role: int = ROLE_STRUCTURAL) -> None:
        """Push one slot."""
        self.values.append(value)
        self.tags.append(tag)
        self.roles.append(role)

    def push_absent(self, position: int, element: int | None = None) -> None:
        """Push the slot of None at a position of the schema, or at an element of the list at that position."""
        self.push(position if element is None else (element + 1) << 32 | position, TAG_NONE)

    def push_opaque(self, kind: int, payload: bytes = b"") -> None:
        """Push the slot of a value that no slot can hold: a fold of its kind and of the bytes that tell it."""
        fold = _fnv1a(bytes((kind,)) + payload) | 1 << 63
        self.push(fold - (1 << 64), TAG_NONE)

    def push_text(self, text: str) -> None:
        """Push the slot of a text: the text itself with its length, or a fold of a longer one."""
        data = text.encode()
        if len(data) > _MAX_SLOT_TEXT:
            self.push_opaque(_OPAQUE_TEXT, data)
        else:
            self.push(len(data) << 56 | int.from_bytes(data, "little"), TAG_INT)

    def push_device(self, device: torch.device) -> None:
        """Push the slot of a device: its type and its index.  A renamed type is the one of PrivateUse1."""
        ordinal = _C10_DEVICE_ORDINALS.get(device.type, _C10_DEVICE_ORDINALS["privateuseone"])
        self.push(ordinal << 8 | (0xff if device.index is None else device.index), TAG_INT)

    def push_value(self, value, role: int) -> None:
        """Push the slot of a value by its Python type: a number, or a value that no slot can hold."""
        if isinstance(value, bool):
            self.push(int(value), TAG_BOOL, role)
        elif isinstance(value, int):
            if value < 1 << 63:
                self.push(value, TAG_INT, role)
            else:
                self.push_opaque(_OPAQUE_UNSIGNED, struct.pack("<QQ", value, 0))
        elif isinstance(value, float):
            self.push(_INT64.unpack(_DOUBLE.pack(value))[0], TAG_FLOAT, role)
        elif isinstance(value, complex):
            self.push_opaque(_OPAQUE_COMPLEX, struct.pack("<dd", value.real, value.imag))
        elif isinstance(value, (torch.SymInt, torch.SymFloat, torch.SymBool)):
            self.push_opaque(_OPAQUE_SYMBOLIC)
        elif isinstance(value, torch.Generator):
            self.push_opaque(_OPAQUE_GENERATOR)
        elif isinstance(value, (torch.TypedStorage, torch.UntypedStorage)):
            self.push_opaque(_OPAQUE_STORAGE)
        elif isinstance(value, torch.Stream):
            self.push_opaque(_OPAQUE_STREAM)
        else:
            self.push_opaque(_OPAQUE_OTHER)


def _extract_inputs(steps: tuple, args: tuple, kwargs: dict) -> tuple[list, _Slots, list[int]]:
    """Walk the arguments of an op by its plan, and return its inputs, its slots and the lengths of its lists.

    Each input is a tensor, or a Python number that PyTorch wraps into a
    tensor.  The walk follows the rules at the head of this section, which
    state the rules of extract_inputs of vessel/torch/crucible_fallback.cpp
    again.  test_mode_entries.py keeps the two statements equal.  The length
    of each list argument is the count of its elements as the caller gave the
    list, which the guard word folds (ListShape of entry_slots.h).

    Complexity: O(arguments + elements of the lists).
    """
    inputs: list = []
    slots = _Slots()
    lengths: list[int] = []
    count = len(args)
    for key, name, default, position, kind, role in steps:
        value = args[key] if key < count else kwargs.get(name, default)
        if value is None:
            slots.push_absent(position)
        elif kind == _KIND_TENSOR:
            inputs.append(value)
            if not isinstance(value, torch.Tensor):
                # A wrapped number is a value and no memory: its input has no
                # data address, and its value is a data slot at the position of
                # its argument (push_wrapped_number of record_kernel.h).  The
                # input of a complex number refuses the op (_fill_number_meta).
                slots.push_value(value, ROLE_DATA)
        elif kind == _KIND_TENSOR_LIST:
            lengths.append(len(value))
            for index, element in enumerate(value):
                if element is None:
                    slots.push_absent(position, index)
                else:
                    inputs.append(element)
        elif kind in _KINDS_OF_LISTS:
            lengths.append(len(value))
            convert = _PLAIN_TYPE_OF_KIND.get(kind)
            for element in value:
                slots.push_value(_as_plain(element, convert), role)
        elif kind == _KIND_TEXT:
            slots.push_text(value)
        elif kind == _KIND_DEVICE:
            slots.push_device(value)
        elif kind in _ORDINALS_OF_KIND:
            ordinal = value if isinstance(value, int) else _ORDINALS_OF_KIND[kind].get(value)
            if ordinal is None:
                slots.push_opaque(_OPAQUE_OTHER)
            else:
                slots.push(ordinal, TAG_INT, role)
        else:
            slots.push_value(_as_plain(value, _PLAIN_TYPE_OF_KIND.get(kind)), role)
    return inputs, slots, lengths


def _as_plain(value, plain_type: type | None):
    """Return a Python number as the type that the stack holds for its argument, such as 1 as 1.0 for a float.

    A value that is no Python number, such as a symbolic integer, and a value of an argument with no such type stay.
    """
    return plain_type(value) if plain_type is not None and isinstance(value, (bool, int, float)) else value


# The Python type of the value that the stack holds for each kind of a number.
# A Scalar keeps the type of its Python number, so it has none.
_PLAIN_TYPE_OF_KIND: dict[int, type] = {
    _KIND_INT: int, _KIND_FLOAT: float, _KIND_BOOL: bool,
    _KIND_INT_LIST: int, _KIND_FLOAT_LIST: float, _KIND_BOOL_LIST: bool,
}

# The kinds of a list whose elements are no tensors.
_KINDS_OF_LISTS = frozenset({_KIND_INT_LIST, _KIND_FLOAT_LIST, _KIND_BOOL_LIST, _KIND_NUMBER_LIST})

# The c10 ordinals of the objects of each kind that the stack holds as an
# integer.
_ORDINALS_OF_KIND = {
    _KIND_DTYPE: _C10_DTYPE_ORDINALS,
    _KIND_LAYOUT: _C10_LAYOUT_ORDINALS,
    _KIND_MEMORY_FORMAT: _C10_MEMORY_FORMAT_ORDINALS,
}


def _extract_outputs(result, num_returns: int) -> list:
    """Return the outputs of an op, as extract_outputs of vessel/torch/crucible_fallback.cpp reads the stack.

    Each output is a tensor, or a Python number, such as the value of
    _local_scalar_dense, that the native path records as a meta of rank zero.
    Complexity: O(returns + elements of the lists).
    """
    if num_returns == 0 or result is None:
        return []
    returned = (result,) if num_returns == 1 else result
    outputs = []
    for value in returned:
        if isinstance(value, (torch.Tensor, bool, int, float, complex)):
            outputs.append(value)
        elif isinstance(value, (list, tuple)):
            outputs.extend(element for element in value if isinstance(element, torch.Tensor))
    return outputs


def _fill_number_meta(meta, number, is_input: bool) -> None:
    """Fill the record of a Python number.

    An input is the tensor of rank zero that PyTorch wraps the number into.
    A wrapped number is a value and no memory, so the record has no data
    address, the memory plan gives it no slot, and its value is a data slot
    of the op (_extract_inputs).  The native paths write the same meta
    (fill_meta of record_kernel.h).  No tag of a slot holds a complex number,
    so its input takes the element type _UNNAMED_ORDINAL, and the trust
    ladder of the C ABI refuses the op, as fill_meta refuses it.  An output is
    the meta of rank zero of scalar_result_meta of vessel/torch/entry_slots.h,
    with no storage.
    """
    kind = complex if isinstance(number, complex) else type(number)
    meta.ndim = 0
    is_refused = is_input and kind is complex
    meta.dtype = _UNNAMED_ORDINAL if is_refused else _WRAPPED_DTYPE.get(kind, _UNNAMED_ORDINAL)
    meta.device_type = _CPU_DEVICE_ORDINAL
    meta.device_idx = -1
    meta.layout = _STRIDED_LAYOUT_ORDINAL
    if is_input:
        # A leaf and contiguous (the flags of fill_meta of record_kernel.h).
        meta.flags = 0x03
        meta.storage_nbytes = _WRAPPED_NBYTES.get(kind, 0)


class _OpPlan(NamedTuple):
    """The walk plan of one operator overload, which the mode builds once.

    steps holds one tuple for each argument of the schema: (key, name,
    default, position, kind, role).  key is the index of the argument in the
    args tuple, which is position, or _KWARG_ONLY for a kwarg-only argument.
    op_traits holds the
    OpTrait bits of the schema: MUTABLE for an op that writes an argument, and
    FOREACH for a fused multi-tensor op, whose name holds "_foreach_"
    (is_foreach_op_name of record_kernel.h).  The C entry reads each other
    field of the op flags from the thread (crucible_dispatch_mode_op).
    """

    name: str
    schema_hash: int
    num_returns: int
    steps: tuple
    op_traits: int


class _CallBlock:
    """The argument block of one shape of an op, which the mode keeps from call to call (CrucibleModeOpArgs).

    A shape is the schema hash, the count of the inputs, the count of the
    outputs and the count of the scalars.  The block holds its arrays, and
    its pointers name them, so a call writes only the elements of the arrays
    and the traits, and it passes one pointer to the C entry.  The entry reads
    each array only during the call, so the next call can write them again.
    """

    __slots__ = ("args", "pointer", "metas", "addresses", "values", "tags", "roles", "lengths")

    def __init__(self, handle: int, schema_hash: int, num_inputs: int, num_outputs: int, num_scalars: int) -> None:
        """Make the block and its arrays for one shape, with the handle of the Vigil of the mode.

        A count of scalars past DispatchLimit.FFI_SCALARS gives the count word
        of the bound plus one, so the entry refuses the op and reads no slot.
        """
        n_metas = num_inputs + num_outputs
        self.metas = (CrucibleMeta * n_metas)() if n_metas > 0 else None
        self.addresses = (ctypes.c_void_p * n_metas)() if n_metas > 0 else None
        self.values = (ctypes.c_int64 * num_scalars)() if num_scalars > 0 else None
        self.tags = (ctypes.c_uint8 * num_scalars)() if num_scalars > 0 else None
        self.roles = (ctypes.c_uint8 * num_scalars)() if num_scalars > 0 else None
        # The lengths of the list arguments of a call (set_lists), room for the
        # most lists that the entry reads.
        self.lengths = (ctypes.c_uint64 * DispatchLimit.FFI_LISTS)()
        self.args = CrucibleModeOpArgs(
            handle=handle, schema_hash=schema_hash,
            tensors=ctypes.cast(self.addresses, ctypes.POINTER(ctypes.c_void_p)) if self.addresses is not None
            else None,
            metas=ctypes.cast(self.metas, ctypes.POINTER(CrucibleMeta)) if self.metas is not None else None,
            scalar_values=ctypes.cast(self.values, ctypes.POINTER(ctypes.c_int64)) if self.values is not None
            else None,
            scalar_tags=ctypes.cast(self.tags, ctypes.POINTER(ctypes.c_uint8)) if self.tags is not None else None,
            scalar_roles=ctypes.cast(self.roles, ctypes.POINTER(ctypes.c_uint8)) if self.roles is not None
            else None,
            list_lengths=ctypes.cast(self.lengths, ctypes.POINTER(ctypes.c_uint64)),
            n_metas=n_metas, num_inputs=num_inputs, num_outputs=num_outputs,
            num_scalars=min(num_scalars, DispatchLimit.FFI_SCALARS + 1))
        self.pointer = ctypes.pointer(self.args)

    def set_lists(self, lengths: list[int]) -> None:
        """Write the lengths of the list arguments of one call.

        A count past DispatchLimit.FFI_LISTS gives the count word of the
        bound plus one, so the entry refuses the op and reads no length.
        O(lists).
        """
        if len(lengths) > DispatchLimit.FFI_LISTS:
            self.args.n_lists = DispatchLimit.FFI_LISTS + 1
            return
        self.lengths[:len(lengths)] = lengths
        self.args.n_lists = len(lengths)


# ─── CrucibleMode ──────────────────────────────────────────────────

class CrucibleMode(TorchDispatchMode):
    """TorchDispatchMode that feeds every ATen op into Crucible's Vigil.

    In RECORDING mode: ops execute eagerly, metadata is recorded.
    In COMPILED mode: guards are checked (still executes eagerly in
    this proof-of-concept — pre-allocated outputs require Tier 2).
    """

    def __init__(self, lib_path=None, verbose=False):
        super().__init__()
        self._vessel = _VesselLib(lib_path)
        # The dispatch library reads the eager word of this thread, which
        # PyTorch keeps partly in the FP control register.  This mode includes
        # no Crucible dispatch key, so the kernels of the library never fire.
        self._dispatch = _DispatchLib()
        # The dispatch library reads each tensor of an op by its address
        # (_DispatchLib.mode_op), and only the GIL keeps the other threads out
        # of that read.
        if not is_gil_enabled():
            raise RuntimeError("the interpreter runs with no GIL, so the dispatch library reads no tensor by its "
                               "address.  Use an interpreter with the GIL")
        # One call reads the eager word of this thread and creates the Vigil
        # under it: a session with no option, which counts in no allocator and
        # sets no TLS state.  The open raises ValueError for a word that the
        # library refuses, and CrucibleWrongThreadError while another thread
        # holds a live Vigil.  The finalizer ends the Vigil (__del__).
        self._handle = self._dispatch.open_session(0).handle
        self._verbose = verbose
        self._op_count = 0
        self._schema_cache = {}
        # The walk plan of each operator overload that the mode saw
        # (_plan_of).  The table holds one plan for each overload, and
        # PyTorch registers a finite set of them (4407 schemas in the build of
        # the fork), so the table holds at most that many plans and the
        # overloads of the custom operators of the program.
        self._plans: dict = {}
        # The argument block of each shape of an op that the mode saw
        # (_CallBlock), by (schema hash, inputs, outputs, scalars).  An op of a
        # list argument has one shape for each length of its list, so the
        # table holds the shapes of the program: a finite set for a model
        # whose layers do not change.
        self._blocks: dict = {}
        self._mode_op = self._dispatch.mode_op
        self._prev_compiled = False

    def __exit__(self, exc_type, exc_value, traceback):
        """Leave the mode, and give up the producer claim of this thread.

        The create of the Vigil and each op claim the thread of the mode
        (crucible_create).  The exit gives the claim up (crucible_release_claim),
        so a mode object that lives on after its context, such as in a
        reference cycle, holds no claim, and a session of another thread can
        start.  The next op of the mode claims the Vigil again.
        """
        try:
            return super().__exit__(exc_type, exc_value, traceback)
        finally:
            if self._handle:
                self._vessel.release_claim(self._handle)

    def __del__(self):
        """End the Vigil of the mode.

        A finalizer raises nothing, so the status of the destroy stays unread.
        The garbage collector can run the finalizer on any thread.  After the
        exit of the mode, the slot of the Vigil is free, and the thread of the
        finalizer claims it and ends the Vigil.  If another thread still holds
        the Vigil, the destroy gives WRONG_THREAD, and the Vigil and its slot
        stay until the end of the process.  This leak is accepted: it reads no
        freed memory, and the slot counts against CRUCIBLE_VIGIL_SLOTS, so a
        create past the limit gives FULL.
        """
        handle = getattr(self, "_handle", 0)
        if handle:
            self._handle = 0
            self._vessel._lib.crucible_destroy(handle)

    # ── Public API ──────────────────────────────────────────────────
    #
    # Each query raises the CrucibleHandleError of crucible_native when the
    # library refuses the handle, such as on a thread that does not hold the
    # Vigil.

    def is_compiled(self):
        return self._vessel.is_compiled(self._handle)

    def active_num_ops(self) -> int:
        """Return the count of the ops of the active region, or 0 with no active region."""
        return self._vessel.active_num_ops(self._handle)

    def compiled_iterations(self):
        return self._vessel.compiled_iterations(self._handle)

    def diverged_count(self):
        return self._vessel.diverged_count(self._handle)

    def flush(self):
        """Wait until the background thread processed each recorded op.

        Raises RuntimeError when the background thread stopped first, or when the
        host refused it memory for the next op, because the ops after that point
        stay unprocessed.
        """
        self._vessel.flush(self._handle)

    # ── Trace export ─────────────────────────────────────────────────

    def export_trace(self, path) -> bool:
        """Write the active region of the Vigil to a .crtrace file.

        The C++ encoder of vessel_api.cpp (crucible_export_crtrace) writes the
        file.  It is the one writer of the format, so the file of this mode
        and the file of the native vessel hold the same fields, the guard word
        of each op included.  The file holds one iteration as the Vigil recorded
        it (CrucibleNative.export_trace).

        Args:
            path: The path of the file to write

        Returns:
            True when the Vigil has an active region and the encoder wrote the
            file, False otherwise
        """
        return bool(self._vessel.export_crtrace(self._handle, str(path)).is_written)

    # ── Dispatch interception ───────────────────────────────────────

    def __torch_dispatch__(self, func, types, args=(), kwargs=None):
        kwargs = kwargs or {}

        # Execute eagerly first (always, in this POC).
        result = func(*args, **kwargs)

        plan = self._plans.get(func)
        if plan is None:
            plan = self._plan_of(func)
        op_name = plan.name
        inputs, slots, lengths = _extract_inputs(plan.steps, args, kwargs)
        outputs = _extract_outputs(result, plan.num_returns)
        num_inputs = len(inputs)
        num_outputs = len(outputs)
        num_scalars = len(slots.values)
        shape = (plan.schema_hash, num_inputs, num_outputs, num_scalars)
        block = self._blocks.get(shape)
        if block is None:
            block = _CallBlock(self._handle, plan.schema_hash, num_inputs, num_outputs, num_scalars)
            self._blocks[shape] = block

        # The records of the op: [inputs..., outputs...].  The C entry fills
        # the record of each tensor, as the native paths fill it (fill_meta of
        # record_kernel.h), each field of it.  A Python number has no
        # TensorImpl, so its address stays None, and this mode clears its
        # record and fills it.
        if block.metas is not None:
            items = inputs + outputs
            block.addresses[:] = [item._cdata if isinstance(item, torch.Tensor) else None for item in items]
            for i, item in enumerate(items):
                if not isinstance(item, torch.Tensor):
                    ctypes.memset(ctypes.addressof(block.metas[i]), 0, ctypes.sizeof(CrucibleMeta))
                    _fill_number_meta(block.metas[i], item, is_input=i < num_inputs)

        # The slots of the op as three arrays of the block, and the lengths of
        # its lists.
        if block.values is not None:
            block.values[:] = slots.values
            block.tags[:] = slots.tags
            block.roles[:] = slots.roles
        block.set_lists(lengths)
        # The C entry reads the other fields of the op flags from the thread.
        # A tensor subclass with __torch_dispatch__ (types is not empty) sets
        # the TORCH_FUNCTION bit, as the Python dispatch key does on the native
        # paths.
        block.args.op_traits = plan.op_traits | (OpTrait.SUBCLASS if types else 0)

        # One call: the records, the op flags, the dispatch, the compiled
        # state, and the eager word of the thread on region entry.
        answer = self._mode_op(block.pointer)
        dr = answer.dispatch
        # A handle that the library refuses, such as on a thread that does not
        # hold the Vigil, raises its error here.  The op already ran eagerly.
        check_handle_status(dr.handle_status, "crucible_dispatch_mode_op")

        self._op_count += 1

        # Log mode transitions
        compiled_now = answer.is_compiled != 0
        if compiled_now and not self._prev_compiled:
            print(f"  [crucible] COMPILED mode activated at op #{self._op_count} "
                  f"({op_name}), action={DispatchAction(dr.action).name}")
        self._prev_compiled = compiled_now

        if self._verbose:
            # The status is a field of the action COMPILED only.
            action = DispatchAction(dr.action)
            label = (f"{action.name}:{DispatchStatus(dr.status).name}"
                     if action == DispatchAction.COMPILED else action.name)
            extra = f" scalars={values}" if num_scalars > 0 else ""
            print(f"  [{label}] {op_name} "
                  f"in={num_inputs} out={num_outputs}{extra}")

        return result

    # ── Helpers ──────────────────────────────────────────────────────

    def _schema_of(self, op_name: str) -> tuple[int, int]:
        """Give the schema hash of the op OP_NAME and the bit set of its structural positions.

        The first call for a name reads both in one C call (plan_schema), which
        also registers the name in the schema tables for the labels of trace
        visualization and diagnostics.  Each later call reads the cache.

        Raises:
            RuntimeError: If the tables hold a different name for the hash
                (COLLISION), or have no room for the name (FULL)
        """
        cached = self._schema_cache.get(op_name)
        if cached is not None:
            return cached
        plan = self._vessel.plan_schema(self._handle, op_name.encode("ascii"))
        # A collision means that two op names give one schema hash, and the
        # table keeps the first name.  A full table keeps each name that it
        # holds, and this op has no name in it.
        if plan.name_result == SchemaNameResult.COLLISION:
            raise RuntimeError(f"crucible: the schema hash {plan.schema_hash} of the op {op_name} names a different "
                               f"op in the schema table")
        if plan.name_result == SchemaNameResult.FULL:
            raise RuntimeError(f"crucible: the schema table has no room for the op {op_name}.  Raise "
                               f"LATE_SCHEMA_TABLE_CAP or LATE_SCHEMA_TABLE_POOL_BYTES in crucible/SchemaTable.h")
        cached = (plan.schema_hash, plan.structural_positions)
        self._schema_cache[op_name] = cached
        return cached

    def _plan_of(self, func) -> _OpPlan:
        """Build the walk plan of an operator overload, keep it in the table of the plans, and return it.

        The type of each argument in the schema gives its kind (_kind_of) and
        its role.  An argument of the type Scalar or float, an optional of one,
        or a list of one, is data (_is_data_type), unless its position is past
        the positions that the native paths name (MAX_SCHEMA_ARGUMENTS) or the
        list of the vessel makes it structural (the structural positions of
        crucible_plan_schema).
        Each argument has a step, because each one gives an input or a slot.

        Complexity: O(arguments of the schema), once for each overload.
        """
        name = func.name()
        schema_hash, structural_positions = self._schema_of(name)
        schema = func._schema
        steps = []
        for position, argument in enumerate(schema.arguments):
            is_data = (position < MAX_SCHEMA_ARGUMENTS and _is_data_type(argument.real_type)
                       and not (structural_positions >> position) & 1)
            default = argument.default_value if argument.has_default_value() else None
            steps.append((_KWARG_ONLY if argument.kwarg_only else position, argument.name, default, position,
                          _kind_of(argument.real_type), ROLE_DATA if is_data else ROLE_STRUCTURAL))
        traits = ((OpTrait.MUTABLE if schema.is_mutable else 0)
                  | (OpTrait.FOREACH if "_foreach_" in name else 0))
        plan = _OpPlan(name, schema_hash, len(schema.returns), tuple(steps), traits)
        self._plans[func] = plan
        return plan

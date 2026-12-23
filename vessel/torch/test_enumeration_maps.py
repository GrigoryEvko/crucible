#!/usr/bin/env python3
"""The fill of the dispatch library records each tensor as the native paths record it.

The C ABI takes a crucible::TensorMeta, so each element type, device and
layout of a tensor becomes the byte of a crucible enumerator.  CrucibleMode
fills the record of each tensor in crucible_dispatch_mode_op, which runs
fill_meta of record_kernel.h, the fill of the native vessel, before the
dispatch of the op.  The test gives the entry the tensors as the inputs of
one op and reads the records after the call.  The checks:

    named       a strided tensor of an element type that crucible names gets
                its crucible ordinals and its rank
    refused     a tensor that a meta cannot describe gets the rank 255, past
                each rank of a meta, so the trust ladder of the C ABI refuses
                its op, as the native vessel refuses it.  So does a tensor of a
                kind that the record path does not read, such as a sparse
                tensor (tensor_kind.h).  A fallback to CPU, to the strided
                layout or to the undefined element type would record the
                tensor as something it is not
    fields      a view, a negative view and a tensor of an autograd graph get
                the sizes, the strides, the offset and the flags of PyTorch
    versions    the version is the count of the version counter of the tensor,
                and 0 for a tensor with no counter, whatever its dispatch
                keys tell
    numbers     a position with no address keeps the record that the caller
                wrote, so the mode fills the record of a Python number

Usage:
    python test_enumeration_maps.py

Exit 0 when each check passes, 1 otherwise.
"""

from __future__ import annotations

import ctypes
import sys
from pathlib import Path

# A caller starts this file by its path, so the vessel directory is not always
# on the import path.
sys.path.insert(0, str(Path(__file__).resolve().parent))

import torch  # noqa: E402

from crucible_native import (  # noqa: E402
    CrucibleMeta,
    CrucibleModeOpArgs,
    _DispatchLib,
    _VesselLib,
    check_handle_status,
)

# The schema hash of the op that carries the tensors.  The Vigil reads it as
# an opaque key.
SCHEMA_HASH = 0x5EED_0E77


class Session:
    """The dispatch library and a live Vigil, whose op carries the tensors of a check."""

    def __init__(self) -> None:
        """Load the two libraries and create a Vigil under the eager word of this thread."""
        self.dispatch = _DispatchLib()
        self.vessel = _VesselLib()
        self.handle = self.vessel.create(self.dispatch.eager_numerics())

    def close(self) -> None:
        """Destroy the Vigil of the session."""
        self.vessel.destroy(self.handle)


# The rank of the record of a tensor that a meta cannot describe.
REFUSED_RANK = 255
# The bits of the flags byte of a record (meta_flags of crucible/TensorMeta.h).
IS_LEAF = 1 << 0
IS_CONTIGUOUS = 1 << 1
HAS_GRAD_FN = 1 << 2
IS_VIEW = 1 << 3
IS_NEG = 1 << 4
# The crucible ordinals of the element types, the device and the layout that
# the named check reads (include/crucible/Types.h).
FLOAT32 = 6
BFLOAT16 = 15
FLOAT8_E8M0FNU = 44
CPU = 0
STRIDED = 0


def records_of(lib: Session, tensors: list[torch.Tensor | None]) -> list[CrucibleMeta]:
    """Fill the records of tensors in one call of the entry, as the inputs of one op, and return them.

    A position of None keeps the record that this function wrote first, a
    record whose output_nr is 77.  The entry fills the records before the
    trust ladder, so a record that the ladder refuses still holds its fill.
    """
    count = len(tensors)
    metas = (CrucibleMeta * count)()
    for meta in metas:
        meta.output_nr = 77
    addresses = (ctypes.c_void_p * count)(*[None if tensor is None else tensor._cdata for tensor in tensors])
    block = CrucibleModeOpArgs(handle=lib.handle, schema_hash=SCHEMA_HASH,
                               tensors=ctypes.cast(addresses, ctypes.POINTER(ctypes.c_void_p)),
                               metas=ctypes.cast(metas, ctypes.POINTER(CrucibleMeta)), n_metas=count,
                               num_inputs=count, num_outputs=0)
    result = lib.dispatch.mode_op(ctypes.byref(block))
    check_handle_status(result.dispatch.handle_status, "crucible_dispatch_mode_op")
    return list(metas)


def check_named(lib: Session) -> list[str]:
    """Return one line for each named tensor that does not get its crucible ordinals."""
    cases = [
        (torch.ones(2, 3), FLOAT32, STRIDED, 2),
        (torch.ones(4, dtype=torch.bfloat16), BFLOAT16, STRIDED, 1),
        (torch.ones(4).to(torch.float8_e8m0fnu), FLOAT8_E8M0FNU, STRIDED, 1),
    ]
    problems: list[str] = []
    records = records_of(lib, [tensor for tensor, _, _, _ in cases])
    for (tensor, dtype, layout, rank), meta in zip(cases, records, strict=True):
        seen = (meta.dtype, meta.device_type, meta.layout, meta.ndim)
        if seen != (dtype, CPU, layout, rank):
            problems.append(f"a {tensor.dtype} tensor of the layout {tensor.layout} gets the record "
                            f"(dtype, device, layout, rank) {seen}, not {(dtype, CPU, layout, rank)}")
    return problems


def check_refused(lib: Session) -> list[str]:
    """Return one line for each tensor that a meta cannot describe and whose record the ladder takes."""
    quantized = torch.quantize_per_tensor(torch.arange(1, 9, dtype=torch.float32), 0.1, 0, torch.qint8)
    cases = {
        "a qint8 tensor": quantized,
        "a uint16 tensor": torch.ones(4, dtype=torch.uint16),
        "a tensor of rank 9": torch.ones([1] * 9),
        "a sparse CSC tensor": torch.eye(3).to_sparse_csc(),
    }
    problems: list[str] = []
    records = records_of(lib, list(cases.values()))
    for name, meta in zip(cases, records, strict=True):
        if meta.ndim != REFUSED_RANK:
            problems.append(f"{name} gets the rank {meta.ndim}, which the trust ladder takes")
    return problems


def check_fields(lib: Session) -> list[str]:
    """Return one line for each field of a view or a graph tensor that differs from PyTorch."""
    base = torch.arange(24, dtype=torch.float32).reshape(4, 6)
    view = base[1:, ::2]
    negative = torch.ones(3, dtype=torch.complex64)._neg_view()
    leaf = torch.ones(3, requires_grad=True)
    graph = leaf * 2
    problems: list[str] = []
    view_meta, negative_meta, graph_meta = records_of(lib, [view, negative, graph])
    sizes = list(view_meta.sizes[:view_meta.ndim])
    strides = list(view_meta.strides[:view_meta.ndim])
    if sizes != list(view.shape) or strides != list(view.stride()):
        problems.append(f"a view gets the sizes {sizes} and the strides {strides}, not {list(view.shape)} and "
                        f"{list(view.stride())}")
    if view_meta.storage_offset != view.storage_offset() or not view_meta.flags & IS_VIEW:
        problems.append("a view gets no offset or no view bit")
    if view_meta.flags & IS_CONTIGUOUS or view_meta.data_ptr != view.data_ptr():
        problems.append("a view with a step gets the contiguous bit or a wrong data pointer")
    if view_meta.storage_nbytes != base.untyped_storage().nbytes() or view_meta.version != view._version:
        problems.append("a view gets a wrong storage size or a wrong version")
    if not negative_meta.flags & IS_NEG:
        problems.append("a negative view gets no negative bit")
    if not graph_meta.flags & HAS_GRAD_FN or graph_meta.flags & IS_LEAF or graph_meta.grad_fn_hash == 0:
        problems.append("a tensor of an autograd graph gets no grad_fn bit or no grad_fn hash, or the leaf bit")
    if graph_meta.requires_grad != 1:
        problems.append("a tensor of an autograd graph gets no requires_grad")
    return problems


def check_versions(lib: Session) -> list[str]:
    """Return one line for each tensor whose record does not hold the count of its writes.

    The version counter of a tensor and its dispatch keys can disagree after tensor.data = other: the keys come from the
    other tensor, and the counter stays.
    """
    with torch.inference_mode():
        untracked, moved, source = torch.zeros(3), torch.zeros(3), torch.zeros(3)
    moved.data = torch.ones(3)
    written, given = torch.zeros(3), torch.zeros(3)
    written.add_(1.0).add_(1.0)
    given.add_(1.0)
    given.data = source
    cases = {
        "a tensor with two writes": (written, 2),
        "a tensor of inference mode": (untracked, 0),
        "a tensor of inference mode with the data of a normal one": (moved, 0),
        "a normal tensor with one write and the data of inference mode": (given, 1),
    }
    if moved.is_inference() or not given.is_inference():
        return ["tensor.data = other does not move the dispatch keys, so the check shows nothing"]
    records = records_of(lib, [tensor for tensor, _ in cases.values()])
    return [f"{name} gets the version {meta.version}, not {version}"
            for (name, (_, version)), meta in zip(cases.items(), records, strict=True) if meta.version != version]


def check_numbers(lib: Session) -> list[str]:
    """Return one line when the fill writes a record that has no address."""
    tensor_meta, number_meta = records_of(lib, [torch.ones(2), None])
    if number_meta.output_nr != 77 or number_meta.ndim != 0:
        return ["the fill wrote the record of a position with no address"]
    if tensor_meta.output_nr != 0 or tensor_meta.ndim != 1:
        return ["the fill did not write the record of a tensor"]
    return []


def main() -> int:
    """Run each check and report."""
    lib = Session()
    try:
        problems = (check_named(lib) + check_refused(lib) + check_fields(lib) + check_versions(lib)
                    + check_numbers(lib))
    finally:
        lib.close()
    for line in problems:
        print(f"  FAIL: {line}")
    if problems:
        return 1
    print("test_enumeration_maps: the fill records each tensor as the native paths record it")
    return 0


if __name__ == "__main__":
    sys.exit(main())

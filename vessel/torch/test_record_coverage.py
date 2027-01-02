#!/usr/bin/env python3
"""The native vessel records the operations and the values that it used to leave out.

Each check records a loop under CrucibleNative until the Vigil activates a
region, exports the region as a .crtrace file, and reads the file back:

    narrow dtypes   an operation on a float8_e8m0fnu tensor and an operation on
                    a float4_e2m1fn_x2 tensor are in the region
    scalar result   aten::_local_scalar_dense, the operation of .item(), has an
                    output meta of rank zero, because its value drives the
                    control flow of the caller
    overflow        a fused update with 40 tensors and 40 step sizes gives an
                    entry whose scalar slots differ when only the last step
                    size differs, and whose records differ when only the shape
                    of the last tensor differs.  The content hash of a region
                    folds the slots and the records
    large storage   a view of one element of a host storage one page past
                    4 GiB keeps the storage size, which 32 bits cannot hold
    data pointers   each meta of the file holds zero in place of the address
                    of its tensor, so two runs export the same bytes
    path parts      the export refuses a path with a ".." part, and it takes
                    a plain path in the same session.  A second export to that
                    path writes the same bytes, and the two exports leave no
                    temporary file in the directory

Usage:
    python test_record_coverage.py

Exit 0 when each check passes, 1 otherwise.
"""

from __future__ import annotations

import ctypes
import struct
import sys
import tempfile
from dataclasses import dataclass
from pathlib import Path

# A caller starts this file by its path, so the vessel directory is not always
# on the import path.
sys.path.insert(0, str(Path(__file__).resolve().parent))

import torch  # noqa: E402

import crucible_mode  # noqa: E402
from crucible_native import CrucibleMeta, CrucibleNative  # noqa: E402

# One intra-op thread and one inter-op thread.  The instruction count of the
# test is then the same in each run, and the budgets of the test launcher hold.
torch.set_num_threads(1)
torch.set_num_interop_threads(1)

# The iteration limit of one recording.  The Vigil activates a region after
# two periods of the loop.
MAX_ITERATIONS = 60

# The tensors and the step sizes of the fused update: more than the 32 slots
# of a frame and the 5 scalars that one entry holds inline.
UPDATE_WIDTH = 40

HEADER = struct.Struct("<4sIII")
# The op record of the version 7 of the format: the four hashes, the five scalar
# values, the three counts, the gradient flag, the packed op flags, the nesting
# depth, the tags of the scalar values, the data slots, and three bytes of pad.
OP_RECORD = struct.Struct("<QQQQ5qHHHBBHHB3x")
NAME_HEAD = struct.Struct("<QH")
# The bytes of one tail record (ScalarTail of crucible/ScalarTail.h).
TAIL_SIZE = 176
META_SIZE = ctypes.sizeof(CrucibleMeta)
META_NDIM_OFFSET = CrucibleMeta.ndim.offset
META_DTYPE_OFFSET = CrucibleMeta.dtype.offset
META_STORAGE_NBYTES_OFFSET = CrucibleMeta.storage_nbytes.offset
META_DATA_PTR_OFFSET = CrucibleMeta.data_ptr.offset

# A storage one page past 4 GiB, a size that 32 bits cannot hold.  The record
# refuses a tensor of the meta device (tensor_kind.h), so the storage is on
# the host.  torch.empty writes no byte of it, and the op reads one element,
# so the test touches one page of it.
LARGE_STORAGE_BYTES = 2**32 + 4096

# The crucible ordinals of the element types that the checks read.
DOUBLE = 7
FLOAT8_E8M0FNU = 44
FLOAT4_E2M1FN_X2 = 45


@dataclass(frozen=True)
class TraceOp:
    """One operation of an exported trace, with the metas of its tensors."""

    schema_hash: int
    scalars: tuple[int, ...]
    num_inputs: int
    num_outputs: int
    metas: tuple[bytes, ...]
    # The packed op flags of the record: the mode bits and the phase.
    flags: int
    # The nesting depth of the op: zero for an op that no recorded op runs.
    depth: int
    # The bytes of the op record, as the file holds them.
    record: bytes
    # The tag of each scalar value, two bits for each, slot 0 in the low bits:
    # 0 INT, 1 FLOAT, 2 BOOL, 3 NONE.
    scalar_types: int

    def scalar_tag(self, slot: int) -> int:
        """Return the tag of the scalar value of one slot."""
        return (self.scalar_types >> (2 * slot)) & 0x3

    def dtypes(self) -> list[int]:
        """Return the element type byte of each meta."""
        return [struct.unpack_from("<b", meta, META_DTYPE_OFFSET)[0] for meta in self.metas]


def read_trace(path: Path) -> list[TraceOp]:
    """Return the operations of a .crtrace file.  O(n) in the size of the file."""
    data = path.read_bytes()
    magic, _version, num_ops, _num_metas = HEADER.unpack_from(data, 0)
    if magic != b"CRTR":
        raise ValueError(f"{path} is no .crtrace file")
    records = []
    offset = HEADER.size
    for _ in range(num_ops):
        records.append((OP_RECORD.unpack_from(data, offset), data[offset:offset + OP_RECORD.size]))
        offset += OP_RECORD.size
    ops = []
    for record, raw in records:
        schema_hash, _shape, _scope, _callsite, *values = record[:9]
        num_inputs, num_outputs, num_scalars = record[9:12]
        flags, depth, scalar_types = record[13], record[14], record[15]
        metas = []
        for _ in range(num_inputs + num_outputs):
            metas.append(data[offset:offset + META_SIZE])
            offset += META_SIZE
        ops.append(TraceOp(schema_hash, tuple(values[:num_scalars]), num_inputs, num_outputs, tuple(metas), flags,
                           depth, raw, scalar_types))
    return ops


def read_schema_names(path: Path) -> dict[int, str]:
    """Return the name table of a .crtrace file, from each schema hash to its name.

    The table follows the metadata records and the tails.  A file with no
    table gives an empty dict.  O(n) in the size of the table.
    """
    data = path.read_bytes()
    _magic, _version, num_ops, num_metas = HEADER.unpack_from(data, 0)
    offset = HEADER.size + num_ops * OP_RECORD.size + num_metas * META_SIZE
    if offset + 4 > len(data):
        return {}
    (num_tails,) = struct.unpack_from("<I", data, offset)
    offset += 4 + num_tails * TAIL_SIZE
    if offset + 4 > len(data):
        return {}
    (num_names,) = struct.unpack_from("<I", data, offset)
    offset += 4
    names = {}
    for _ in range(num_names):
        schema, length = NAME_HEAD.unpack_from(data, offset)
        offset += NAME_HEAD.size
        names[schema] = data[offset:offset + length].decode("ascii")
        offset += length
    return names


def schema_hash(name: str) -> int:
    """Return the schema hash of an operator name such as aten::add.Tensor."""
    return crucible_mode._schema_hash(name.encode("ascii"))


def record(step, directory: Path, label: str) -> list[TraceOp]:
    """Record step() under CrucibleNative until a region is active, and return its operations."""
    path = directory / f"{label}.crtrace"
    with CrucibleNative() as ctx:
        for _ in range(MAX_ITERATIONS):
            step()
            if ctx.active_num_ops() > 0:
                break
            ctx.flush()
        if not ctx.export_trace(str(path)):
            raise RuntimeError(f"{label}: no region after {MAX_ITERATIONS} iterations")
    return read_trace(path)


def narrow_step() -> None:
    """One iteration over the two narrow element types and one .item()."""
    source = torch.arange(1, 9, dtype=torch.float32)
    scale = source.to(torch.float8_e8m0fnu)
    widened = scale.to(torch.float32)
    packed = torch.zeros(4, dtype=torch.uint8).view(torch.float4_e2m1fn_x2)
    restored = packed.view(torch.uint8)
    total = (widened * 2).sum().item()
    del restored, total


def update_step(last_step_size: float, last_extent: int):
    """Return one iteration of a fused update with UPDATE_WIDTH tensors and step sizes.

    The CPU kernel of the fused update calls add_ once for each tensor, and the
    vessel records each call.  The detector keys an operation by its schema and
    its shape, so tensor i has the extent i + 1.  Then no run of those calls
    repeats, and the only period is the full step, which holds the fused update.
    last_extent must be more than UPDATE_WIDTH - 1.
    """
    tensors = [torch.zeros(extent) for extent in range(1, UPDATE_WIDTH)] + [torch.zeros(last_extent)]
    step_sizes = [0.5] * (UPDATE_WIDTH - 1) + [last_step_size]

    def step() -> None:
        torch._foreach_add_(tensors, step_sizes)

    return step


def large_storage_step():
    """Return one iteration of an operation on one element of a host tensor of LARGE_STORAGE_BYTES bytes."""
    large = torch.empty(LARGE_STORAGE_BYTES, dtype=torch.uint8)[:1]

    def step() -> None:
        large.add(1)

    return step


def check_narrow_dtypes(ops: list[TraceOp]) -> list[str]:
    """Return one line for each narrow element type that no recorded operation has."""
    seen = {dtype for op in ops for dtype in op.dtypes()}
    problems = []
    for name, ordinal in (("float8_e8m0fnu", FLOAT8_E8M0FNU), ("float4_e2m1fn_x2", FLOAT4_E2M1FN_X2)):
        if ordinal not in seen:
            problems.append(f"no recorded operation has a {name} tensor")
    return problems


def check_scalar_result(ops: list[TraceOp]) -> list[str]:
    """Return one line when the value of .item() has no output meta of rank zero."""
    wanted = schema_hash("aten::_local_scalar_dense")
    recorded = [op for op in ops if op.schema_hash == wanted]
    if not recorded:
        return ["the region holds no aten::_local_scalar_dense"]
    op = recorded[0]
    if op.num_outputs != 1:
        return [f"aten::_local_scalar_dense has {op.num_outputs} output metas, not 1"]
    output = op.metas[op.num_inputs]
    ndim = output[META_NDIM_OFFSET]
    dtype = struct.unpack_from("<b", output, META_DTYPE_OFFSET)[0]
    if ndim != 0 or dtype != DOUBLE:
        return [f"the output meta of aten::_local_scalar_dense has rank {ndim} and element type {dtype}"]
    return []


def check_large_storage(ops: list[TraceOp]) -> list[str]:
    """Return one line when no recorded tensor has the storage size LARGE_STORAGE_BYTES."""
    sizes = {struct.unpack_from("<Q", meta, META_STORAGE_NBYTES_OFFSET)[0] for op in ops for meta in op.metas}
    if LARGE_STORAGE_BYTES not in sizes:
        return [f"no recorded tensor has the storage size {LARGE_STORAGE_BYTES}, only {sorted(sizes)}"]
    return []


def check_data_pointers(ops: list[TraceOp]) -> list[str]:
    """Return one line when a meta of the file holds a data address that is not zero."""
    addresses = {struct.unpack_from("<Q", meta, META_DATA_PTR_OFFSET)[0] for op in ops for meta in op.metas}
    if addresses - {0}:
        return [f"{len(addresses - {0})} metas of the file hold a data address, which differs in each run"]
    return []


def check_path_parts(directory: Path) -> list[str]:
    """Return one line when the export takes a path with a ".." part, or refuses a plain path.

    The export writes a temporary file beside its path and renames it onto the path.  So two exports of one region
    to one path give the same bytes, and they leave no temporary file.
    """
    (directory / "sub").mkdir(exist_ok=True)
    with CrucibleNative() as ctx:
        for _ in range(MAX_ITERATIONS):
            narrow_step()
            if ctx.active_num_ops() > 0:
                break
            ctx.flush()
        if ctx.active_num_ops() == 0:
            return [f"no region after {MAX_ITERATIONS} iterations"]
        problems = []
        if ctx.export_trace(str(directory / "sub" / ".." / "parts.crtrace")):
            problems.append('the export took a path with a ".." part')
        plain = directory / "plain.crtrace"
        if not ctx.export_trace(str(plain)):
            return [*problems, "the export refused a plain path"]
        first = plain.read_bytes()
        if not ctx.export_trace(str(plain)):
            problems.append("a second export to the same path failed")
        elif plain.read_bytes() != first:
            problems.append("two exports of one region to one path wrote different bytes")
        left = sorted(path.name for path in directory.glob("plain.crtrace.tmp-*"))
        if left:
            problems.append(f"the exports left the temporary files {left}")
    return problems


def update_parts(ops: list[TraceOp]) -> tuple[tuple[int, ...], tuple[bytes, ...]]:
    """Return the scalar slots and the records of the fused update of a region."""
    wanted = schema_hash("aten::_foreach_add_.ScalarList")
    for op in ops:
        if op.schema_hash == wanted:
            return op.scalars, op.metas
    raise RuntimeError("the region holds no aten::_foreach_add_.ScalarList")


def check_overflow(directory: Path) -> list[str]:
    """Return one line for each pair of updates that the slots and the records do not tell apart."""
    base = update_parts(record(update_step(0.25, 64), directory, "base"))
    again = update_parts(record(update_step(0.25, 64), directory, "again"))
    step_size = update_parts(record(update_step(0.75, 64), directory, "step_size"))
    extent = update_parts(record(update_step(0.25, 65), directory, "extent"))
    problems = []
    if base != again:
        problems.append("one update recorded two times gives two different entries")
    if base[0] == step_size[0]:
        problems.append("two updates that differ only in the last step size give the same scalar slots")
    if len(base[1]) != UPDATE_WIDTH or base[1] == extent[1]:
        problems.append(f"the records of an update of {UPDATE_WIDTH} tensors hold {len(base[1])} of them, or they do "
                        f"not change with the shape of the last one")
    return problems


def main() -> int:
    """Run each check and report."""
    with tempfile.TemporaryDirectory(prefix="crucible-record-coverage-") as scratch:
        directory = Path(scratch)
        narrow_ops = record(narrow_step, directory, "narrow")
        problems = check_narrow_dtypes(narrow_ops) + check_scalar_result(narrow_ops) + check_overflow(directory)
        problems += check_large_storage(record(large_storage_step(), directory, "large"))
        problems += check_data_pointers(narrow_ops) + check_path_parts(directory)
    for line in problems:
        print(f"  FAIL: {line}")
    if problems:
        return 1
    print("test_record_coverage: each check passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())

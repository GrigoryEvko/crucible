#!/usr/bin/env python3
"""The prepare of a replay refuses a region with a tensor on another device than the CPU.

A replay calls each kernel at the CPU key and compares input bytes on the host.
A plan of a region on a GPU would thus read device addresses on the host.  The
host of the tests has no GPU, so no tensor of PyTorch is on one here.  The C
entry of the record takes the records of a caller, so each check records a loop
of one op whose records name a device, until the region of the loop replays.
Then it asks the replay module for a plan:

    other device    the prepare of aten::relu on the first GPU gives the outcome
                    ARGUMENT_KIND and names the op.  With the same records on
                    the CPU, the prepare comes as far as the sources and gives
                    BINDING, because the call gives no tensor
    draws           the prepare of an attention on the first GPU gives RANDOM
                    for a forward that kept the generator of the CPU, because
                    that state tells nothing of the generator of a GPU.  On the
                    CPU, the same op passes the scan of the draws

The checks call no kernel and read no address of a record.

Usage:
    python test_replay_devices.py

Exit 0 when each check passes, 1 otherwise.
"""

from __future__ import annotations

import ctypes
import sys
from pathlib import Path
from typing import Any, NamedTuple

# A caller starts this file by its path, so the vessel directory is not always
# on the import path.
sys.path.insert(0, str(Path(__file__).resolve().parent))

import torch  # noqa: E402

# The import sets one intra-op thread and one inter-op thread.  PyTorch refuses
# a second set of the inter-op threads, so this file does not set them again.
from test_outside_schema_names import register_name  # noqa: E402
from test_record_coverage import schema_hash  # noqa: E402

from crucible_native import (  # noqa: E402
    CrucibleMeta,
    CrucibleNative,
    DispatchAction,
    ForwardMark,
    ReplayOutcome,
    SchemaNameResult,
)

# The most iterations of a loop before its region must replay.
MAX_ITERATIONS = 64
# The c10 ordinals of the element type float32 and of the two device types.
FLOAT = 6
CPU = 0
CUDA = 1
# The address of the first record.  No check reads it, and the records after it
# take the next pages.
FIRST_ADDRESS = 0x7F0000000000
PAGE = 4096
# The parts of the pinned state of a prepare, which are empty here.
NO_PINS = ((),) * 8

RELU = "aten::relu"
ATTENTION = "aten::_scaled_dot_product_flash_attention_for_cpu"


class Region(NamedTuple):
    """A loop of one op: its name, its counts of tensors, and the device type of each record."""

    name: str
    num_inputs: int
    num_outputs: int
    device_type: int


def make_records(region: Region) -> ctypes.Array:
    """Return the records of the op: tensors of four floats, each with an address of its own.  Linear in the tensors."""
    records = (CrucibleMeta * (region.num_inputs + region.num_outputs))()
    for index, record in enumerate(records):
        record.ndim = 1
        record.sizes[0] = 4
        record.strides[0] = 1
        record.dtype = FLOAT
        record.device_type = region.device_type
        record.device_idx = -1 if region.device_type == CPU else 0
        record.data_ptr = FIRST_ADDRESS + index * PAGE
        record.storage_nbytes = 16
    return records


def prepare_region(region: Region) -> tuple[ReplayOutcome, str | None]:
    """Record the loop of the region until it replays, and return the outcome and the op of a prepare with no tensor.

    Raises:
        RuntimeError: If an entry refuses the name or a record, or the loop does not replay
    """
    records = make_records(region)
    with CrucibleNative() as ctx, torch.no_grad():
        # The record path registers the name of an operator that it meets, and
        # this loop runs no operator.
        if register_name(ctx, region.name, region.name) != SchemaNameResult.REGISTERED:
            raise RuntimeError(f"the C entry refuses the name of {region}")
        dispatch_op = ctx._vessel._lib.crucible_dispatch_op
        module: Any = ctx._dispatch.replay_module()
        for _ in range(MAX_ITERATIONS):
            # Each op is one forward of the model with the number 0, because a
            # plan stands only for whole forwards.
            module.mark_forward(ctx._handle, int(ForwardMark.ENTRY))
            result = dispatch_op(ctx._handle, schema_hash(region.name), region.num_inputs, region.num_outputs, records,
                                 len(records))
            module.mark_forward(ctx._handle, int(ForwardMark.RETURNED))
            if result.action == DispatchAction.REFUSED:
                raise RuntimeError(f"the C entry refuses a record of {region}")
            ctx.flush()
            if ctx.is_compiled():
                break
        else:
            raise RuntimeError(f"the loop of {region} does not replay after {MAX_ITERATIONS} iterations")
        prepared = module.prepare(ctx._handle, NO_PINS, (), (), (), (None,), False)
        return ReplayOutcome(prepared[0]), prepared[1]


def main() -> int:
    """Run each check and report."""
    expected = {
        Region(RELU, 1, 1, CPU): (ReplayOutcome.BINDING, None),
        Region(RELU, 1, 1, CUDA): (ReplayOutcome.ARGUMENT_KIND, RELU),
        Region(ATTENTION, 3, 2, CPU): (ReplayOutcome.ARGUMENT_KIND, ATTENTION),
        Region(ATTENTION, 3, 2, CUDA): (ReplayOutcome.RANDOM, ATTENTION),
    }
    problems = []
    for region, answer in expected.items():
        found = prepare_region(region)
        print(f"  {region.name} on the device type {region.device_type}: {found[0].name} {found[1]}")
        if found != answer:
            problems.append(f"{region} gives {found[0].name} for {found[1]}, not {answer[0].name} for {answer[1]}")
    for line in problems:
        print(f"  FAIL: {line}")
    if problems:
        return 1
    print("test_replay_devices: the prepare refuses each region on another device")
    return 0


if __name__ == "__main__":
    sys.exit(main())

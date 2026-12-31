#!/usr/bin/env python3
"""A raw allocation of the CPU allocator frees the right block across the phases of a session.

oneDNN allocates its buffers through raw_allocate of the CPU allocator, and
frees them through the raw deleter of the CPU allocator that is current at
the free (IDeepRegistration.cpp of PyTorch).  A session keeps the CPU
allocator of PyTorch: the generation of a storage comes from its StorageImpl
(storage_generation.h).  So a buffer made in one phase of a session and freed
in another frees through the allocator that made it.  With the switch of
tensor_memory.h on, the allocator changes one time, and test_tensor_memory
makes sure of these frees.

Each check runs in a child process, so an abort ends only the child:

    detach            an mkldnn tensor made in a session and freed after it
    attach            an mkldnn tensor made before a session and freed in it
    record to replay  an mkldnn tensor made while the Vigil records and freed
                      while it replays
    replay to record  an mkldnn tensor made while the Vigil replays and freed
                      after a divergence, while it records
    zero bytes        an empty tensor and an empty mkldnn tensor made in a
                      session and freed after it
    plain             a plain tensor made in a session and freed after it, and
                      its known generation in the session

Usage:
    python test_raw_allocation.py

Exit 0 when each check passes, 1 otherwise.
"""

from __future__ import annotations

import os
import subprocess
import sys
from pathlib import Path

# A caller starts this file by its path, so the vessel directory is not always
# on the import path.
VESSEL_DIRECTORY = Path(__file__).resolve().parent

# The most seconds of a child.
CHILD_SECONDS = 600

PRELUDE = """
import gc
import sys
sys.path.insert(0, sys.argv[1])
import torch
import torch.nn as nn
torch.set_num_threads(1)
torch.set_num_interop_threads(1)
torch.manual_seed(42)
from crucible_native import CrucibleNative

model = nn.Sequential(nn.Linear(32, 32), nn.ReLU(), nn.Linear(32, 4)).eval()
inputs = torch.randn(8, 32)
source = torch.randn(16, 16)

def reach_replay(ctx):
    for _ in range(64):
        with torch.no_grad():
            model(inputs)
        ctx.flush()
        if ctx.is_compiled():
            return True
    return False

def mkldnn_of(tensor):
    return tensor.to_mkldnn()
"""

DETACH = PRELUDE + """
with CrucibleNative() as ctx:
    buffer = mkldnn_of(source)
dense = buffer.to_dense()
del buffer
gc.collect()
print(f"the buffer keeps its values: {torch.equal(dense, source)}", flush=True)
print("the child ended", flush=True)
"""

ATTACH = PRELUDE + """
buffer = mkldnn_of(source)
with CrucibleNative() as ctx:
    dense = buffer.to_dense()
    del buffer
    gc.collect()
print(f"the buffer keeps its values: {torch.equal(dense, source)}", flush=True)
print("the child ended", flush=True)
"""

RECORD_TO_REPLAY = PRELUDE + """
with CrucibleNative() as ctx:
    buffer = mkldnn_of(source)
    dense = buffer.to_dense()
    print(f"the session replays: {reach_replay(ctx)}", flush=True)
    # The forward replays, so the prior allocator is the CPU allocator, and
    # no op runs between it and the free.
    with torch.no_grad():
        model(inputs)
    del buffer
    gc.collect()
    with torch.no_grad():
        model(inputs)
print(f"the buffer keeps its values: {torch.equal(dense, source)}", flush=True)
print("the child ended", flush=True)
"""

REPLAY_TO_RECORD = PRELUDE + """
with CrucibleNative() as ctx:
    print(f"the session replays: {reach_replay(ctx)}", flush=True)
    with torch.no_grad():
        model(inputs)
    buffer = mkldnn_of(source)
    with torch.no_grad():
        model(torch.randn(3, 32))
    dense = buffer.to_dense()
    del buffer
    gc.collect()
print(f"the buffer keeps its values: {torch.equal(dense, source)}", flush=True)
print("the child ended", flush=True)
"""

ZERO_BYTES = PRELUDE + """
with CrucibleNative() as ctx:
    empty = torch.empty(0)
    empty_buffer = mkldnn_of(torch.empty(0, 4))
del empty, empty_buffer
gc.collect()
print("the empty tensors end", flush=True)
print("the child ended", flush=True)
"""

PLAIN = PRELUDE + """
with CrucibleNative() as ctx:
    plain = source.clone()
    generation = ctx._dispatch.storage_generation(plain)
print(f"the generation is known: {0 < generation < (1 << 31)}", flush=True)
values = plain.clone()
del plain
gc.collect()
print(f"the tensor keeps its values: {torch.equal(values, source)}", flush=True)
print("the child ended", flush=True)
"""

CASES = {
    "detach": (DETACH, ("the buffer keeps its values: True",)),
    "attach": (ATTACH, ("the buffer keeps its values: True",)),
    "record to replay": (RECORD_TO_REPLAY, ("the session replays: True", "the buffer keeps its values: True")),
    "replay to record": (REPLAY_TO_RECORD, ("the session replays: True", "the buffer keeps its values: True")),
    "zero bytes": (ZERO_BYTES, ("the empty tensors end",)),
    "plain": (PLAIN, ("the generation is known: True", "the tensor keeps its values: True")),
}


def run_child(code: str) -> subprocess.CompletedProcess[str] | None:
    """Run CODE in a child interpreter with the vessel directory, and give its result, or None after a timeout."""
    try:
        return subprocess.run([sys.executable, "-E", "-B", "-c", code, str(VESSEL_DIRECTORY)],
                              env=dict(os.environ), capture_output=True, text=True, timeout=CHILD_SECONDS,
                              check=False)
    except subprocess.TimeoutExpired:
        return None


def main() -> int:
    """Run each case and report."""
    problems: list[str] = []
    for name, (code, markers) in CASES.items():
        child = run_child(code)
        if child is None:
            problems.append(f"{name}: the child did not end in {CHILD_SECONDS} s")
            continue
        if child.returncode != 0:
            problems.append(f"{name}: the child ends with {child.returncode}: {child.stderr[-2000:]!r}")
        for marker in (*markers, "the child ended"):
            if marker not in child.stdout:
                problems.append(f"{name}: the child does not print {marker!r}: {child.stdout!r}")
    for line in problems:
        print(f"  FAIL: {line}")
    if problems:
        return 1
    print("test_raw_allocation: each check passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())

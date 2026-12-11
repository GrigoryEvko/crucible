#!/usr/bin/env python3
"""A session runs the ops of each tensor kind that a meta cannot read, and ends no process.

The record path reads each tensor of an op in a noexcept path, where an
error of c10 or of Python ends the process.  Four kinds raise such an error
on a read that a meta needs:

    inference  an inference tensor (torch.inference_mode) tracks no version,
               and a read of its version counter raises an error.  The record
               keeps the version zero, and the session still forms a region
    nested     a nested tensor (torch.nested.nested_tensor) raises an error on
               sizes().  The record refuses the op, and the op runs eagerly
    jagged     a jagged nested tensor has a ragged size that is a nested int,
               a symbolic size, so sizes() raises the error of Python.  The
               record refuses the op
    symbolic   a fake tensor of a shape environment has symbolic sizes, so
               sizes() raises an error.  The record refuses the op

Each kind runs in a child process, so an abort ends only the child.  Each
child compares its result with the eager result of the same ops.

Usage:
    python test_record_tensor_kinds.py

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
import sys
sys.path.insert(0, sys.argv[1])
import torch
import torch.nn as nn
torch.set_num_threads(1)
torch.set_num_interop_threads(1)
torch.manual_seed(42)
from crucible_native import CrucibleNative
"""

INFERENCE = PRELUDE + """
model = nn.Sequential(nn.Linear(64, 64), nn.ReLU(), nn.Linear(64, 8)).eval()
inputs = torch.randn(16, 64)
with torch.inference_mode():
    eager = model(inputs)
results = []
with CrucibleNative() as ctx:
    for _ in range(64):
        with torch.inference_mode():
            results.append(model(inputs))
        ctx.flush()
        if ctx.is_compiled():
            break
    print(f"the session replays: {ctx.is_compiled()}", flush=True)
print(f"each forward gives the eager result: {all(torch.equal(out, eager) for out in results)}", flush=True)
print("the child ended", flush=True)
"""

NESTED = PRELUDE + """
parts = [torch.randn(2, 3), torch.randn(4, 3)]
def ops():
    return (torch.nested.nested_tensor(parts) * 2.0).relu()
eager = ops()
with CrucibleNative() as ctx:
    result = ops()
print(f"the ops give the eager result: {all(torch.equal(a, b) for a, b in zip(result.unbind(), eager.unbind()))}",
      flush=True)
print("the child ended", flush=True)
"""

JAGGED = PRELUDE + """
parts = [torch.randn(2, 3), torch.randn(4, 3)]
def ops():
    return (torch.nested.nested_tensor(parts, layout=torch.jagged) * 2.0).relu()
eager = ops()
with CrucibleNative() as ctx:
    result = ops()
print(f"the ops give the eager result: {all(torch.equal(a, b) for a, b in zip(result.unbind(), eager.unbind()))}",
      flush=True)
print("the child ended", flush=True)
"""

SYMBOLIC = PRELUDE + """
from torch._subclasses.fake_tensor import FakeTensorMode
from torch.fx.experimental.symbolic_shapes import DimDynamic, ShapeEnv, StatelessSymbolicContext
mode = FakeTensorMode(shape_env=ShapeEnv())
dynamic = StatelessSymbolicContext(dynamic_sizes=[DimDynamic.DYNAMIC, DimDynamic.DYNAMIC])
fake = mode.from_tensor(torch.randn(4, 4), symbolic_context=dynamic)
with CrucibleNative() as ctx:
    with mode:
        result = (fake * 2.0).relu()
print(f"the ops keep the symbolic shape: {str(result.shape[0]).startswith('s')}", flush=True)
print("the child ended", flush=True)
"""

CASES = {
    "inference": (INFERENCE, ("the session replays: True", "each forward gives the eager result: True")),
    "nested": (NESTED, ("the ops give the eager result: True",)),
    "jagged": (JAGGED, ("the ops give the eager result: True",)),
    "symbolic": (SYMBOLIC, ("the ops keep the symbolic shape: True",)),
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
    print("test_record_tensor_kinds: each check passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())

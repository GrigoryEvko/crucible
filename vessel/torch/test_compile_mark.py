#!/usr/bin/env python3
"""An attach marks the forward against torch.compile only once torch._dynamo is loaded.

torch.compiler.disable loads torch._dynamo, about 130k objects that each full
collection of the garbage collector walks.  The checks run in child
processes, each with a fresh interpreter:

    no dynamo  an attach and its forwards load no torch._dynamo module
    later      dynamo loaded after the attach: the next forward takes the
               mark, and torch.compile of the model then compiles no graph

Usage:
    python test_compile_mark.py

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
torch.manual_seed(42)
from crucible_native import attach

model = nn.Sequential(nn.Linear(16, 16), nn.ReLU(), nn.Linear(16, 4))
inputs = torch.randn(8, 16)
"""

NO_DYNAMO = PRELUDE + """
with attach(model):
    for _ in range(4):
        model(inputs)
    print(f"no dynamo module: {'torch._dynamo' not in sys.modules}", flush=True)
print("the child ended", flush=True)
"""

LATER = PRELUDE + """
with attach(model):
    model(inputs)
    import torch._dynamo
    from torch._dynamo.testing import CompileCounter
    model(inputs)
    counter = CompileCounter()
    compiled = torch.compile(model, backend=counter)
    result = compiled(inputs)
    print(f"no graph compiles: {counter.frame_count == 0}", flush=True)
    print(f"the result is the eager result: {torch.equal(result, model(inputs))}", flush=True)
print("the child ended", flush=True)
"""

CASES = {
    "no dynamo": (NO_DYNAMO, ("no dynamo module: True",)),
    "later": (LATER, ("no graph compiles: True", "the result is the eager result: True")),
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
    print("test_compile_mark: each check passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())

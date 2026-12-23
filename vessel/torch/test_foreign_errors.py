#!/usr/bin/env python3
"""An error of PyTorch in a C entry of the dispatch library is a status with a text, and the process continues.

PyTorch reports an error with a C++ exception.  ctypes has no C++ unwind, so
each C entry of the dispatch library is noexcept, and an entry that calls
PyTorch code that can throw catches the error at its boundary.  The entry gives
the status FOREIGN_ERROR, and crucible_dispatch_last_error gives the text of the
error.

A replay runs the kernels of PyTorch with no dispatcher around them, so an error
of a kernel reaches the entry of the replay.  The kernel of
aten::_pack_padded_sequence refuses lengths that are not sorted.  The text of
that error is longer than the 208 bytes that the library keeps, so the Python
text ends with a cut mark.

The check runs in a child process, because the defect that it finds ends the
process:

    kernel  a replayed kernel raises an error: the replay gives the outcome
            KERNEL_ERROR, the library keeps the text with a cut mark, the
            caller gets the RuntimeError of the eager forward, and the
            session replays the next good call

Usage:
    python test_foreign_errors.py

Exit 0 when each check passes, 1 otherwise.
"""

from __future__ import annotations

import os
import re
import subprocess
import sys
from pathlib import Path

# A caller starts this file by its path, so the vessel directory is not always
# on the import path.
VESSEL_DIRECTORY = Path(__file__).resolve().parent

# The most seconds of the child.
CHILD_SECONDS = 600

# The bytes of the text of an error that the dispatch library keeps.
KEPT_BYTES = 208

# The child prints what it sees, so the parent judges each line.
KERNEL = """
import re
import sys
sys.path.insert(0, sys.argv[1])
import torch
from torch import nn
torch.set_num_threads(1)
torch.set_num_interop_threads(1)
from crucible_native import CrucibleNative, ReplayOutcome

class Pack(nn.Module):
    def __init__(self):
        super().__init__()
        self.rows = nn.Parameter(torch.rand(4, 2, 3))

    def forward(self, lengths):
        data, _ = torch._VF._pack_padded_sequence(self.rows, lengths, False)
        return torch.tanh(torch.relu(data) * 2.0) + 1.0

model = Pack()
is_sorted, is_not_sorted = torch.tensor([4, 3]), torch.tensor([3, 4])
with CrucibleNative() as ctx, torch.no_grad():
    ctx.enable_region_replay(model)

    def replays():
        done = ctx.replay_outcomes[ReplayOutcome.DONE]
        for _ in range(64):
            model(is_sorted)
            ctx.flush()
        return ctx.replay_outcomes[ReplayOutcome.DONE] > done

    print(f"the forward replays before the error: {replays()}", flush=True)
    try:
        model(is_not_sorted)
    except RuntimeError as error:
        print(f"the caller gets the error of the kernel: {'must be sorted' in str(error)}", flush=True)
    print(f"the replay gives KERNEL_ERROR: {ctx.replay_outcomes[ReplayOutcome.KERNEL_ERROR] == 1}", flush=True)
    text = ctx._dispatch.last_error_text()
    print(f"the kept text is the text of the kernel: {'must be sorted' in text}", flush=True)
    cut = re.search(r"\\[cut: (\\d+) of (\\d+) bytes\\]$", text)
    if cut:
        print(f"cut: {cut.group(1)} of {cut.group(2)}", flush=True)
    print(f"the forward replays after the error: {replays()}", flush=True)
print("the child ended", flush=True)
"""


def run_child(code: str) -> subprocess.CompletedProcess[str] | None:
    """Run CODE in a child interpreter with the vessel directory, and give its result, or None after a timeout."""
    try:
        return subprocess.run([sys.executable, "-E", "-B", "-c", code, str(VESSEL_DIRECTORY)],
                              env=dict(os.environ), capture_output=True, text=True, timeout=CHILD_SECONDS,
                              check=False)
    except subprocess.TimeoutExpired:
        return None


def check_cut(problems: list[str], stdout: str) -> None:
    """Expect the kept text to end with a cut mark of KEPT_BYTES bytes of a longer text."""
    found = re.search(r"^cut: (\d+) of (\d+)$", stdout, re.MULTILINE)
    if found is None:
        problems.append(f"kernel: the kept text has no cut mark: {stdout!r}")
        return
    kept, full = int(found.group(1)), int(found.group(2))
    if kept != KEPT_BYTES or full <= KEPT_BYTES:
        problems.append(f"kernel: the library keeps {kept} of {full} bytes, not {KEPT_BYTES} of more")


def main() -> int:
    """Run the check and report."""
    problems: list[str] = []
    child = run_child(KERNEL)
    if child is None:
        problems.append(f"kernel: the child did not end in {CHILD_SECONDS} s")
    else:
        if child.returncode != 0:
            problems.append(f"kernel: the child ends with {child.returncode}: {child.stderr[-2000:]!r}")
        for marker in ("the forward replays before the error: True", "the caller gets the error of the kernel: True",
                       "the replay gives KERNEL_ERROR: True", "the kept text is the text of the kernel: True",
                       "the forward replays after the error: True", "the child ended"):
            if marker not in child.stdout:
                problems.append(f"kernel: the child does not print {marker!r}: {child.stdout!r}")
        check_cut(problems, child.stdout)
    for line in problems:
        print(f"  FAIL: {line}")
    if problems:
        return 1
    print("test_foreign_errors: each check passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())

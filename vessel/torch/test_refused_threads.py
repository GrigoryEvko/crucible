#!/usr/bin/env python3
"""A host that refuses a thread gives a Python error at the open of a session, and the program goes on.

The open of a session starts the five threads of the background pipeline.  The child of the test lowers its limit of
the threads of the user (RLIMIT_NPROC) to zero, so the C library refuses the first of them, as it does on a host with
no thread left.  The test makes sure of these facts:

    refused     the open raises CrucibleNoThreadError
    goes on     the ops of the program run with no session, and they give their values
    later       with the limit of before, a later session opens, and its pipeline processes the ops

The kernel does not hold a privileged user to that limit.  The test then writes its skip line and passes.  The test
test_vessel_start_refusals of the C++ tests refuses each of the five threads in turn.

Usage:
    python test_refused_threads.py

Exit 0 when each check passes, 1 otherwise.
"""

from __future__ import annotations

import sys

from child_runner import run_children, problems_of_child, words_of_code

# The line of a child whose user the kernel does not hold to the limit.
SKIPPED = "the kernel holds this user to no limit of the threads"

# The lines of the child, in the order of the facts.
MARKERS = ("the open raised CrucibleNoThreadError", "the ops give their values with no session",
           "a later session processed its ops")

REFUSED = f"""
import resource
import sys
import threading
sys.path.insert(0, sys.argv[1])
import torch
torch.set_num_threads(1)
torch.set_num_interop_threads(1)
from crucible_native import CrucibleNative, CrucibleNoThreadError

def is_held_to_the_limit():
    try:
        thread = threading.Thread(target=lambda: None)
        thread.start()
    except RuntimeError:
        return True
    thread.join()
    return False

soft, hard = resource.getrlimit(resource.RLIMIT_NPROC)
resource.setrlimit(resource.RLIMIT_NPROC, (0, hard))
if not is_held_to_the_limit():
    print({SKIPPED!r}, flush=True)
    sys.exit(0)
try:
    with CrucibleNative():
        print("the open gave a session", flush=True)
except CrucibleNoThreadError:
    print({MARKERS[0]!r}, flush=True)
if torch.relu(torch.ones(16) * 2.0 + 1.0).sum().item() == 48.0:
    print({MARKERS[1]!r}, flush=True)
resource.setrlimit(resource.RLIMIT_NPROC, (soft, hard))
with CrucibleNative() as session:
    torch.relu(torch.ones(16) * 2.0 + 1.0)
    session.flush()
print({MARKERS[2]!r}, flush=True)
"""


def main() -> int:
    """Run the child, print each problem, and give the exit code of the test."""
    child = run_children([words_of_code(REFUSED)])[0]
    if child is not None and child.returncode == 0 and SKIPPED in child.stdout:
        print(f"test_refused_threads: [skipped] {SKIPPED}")
        return 0
    problems = problems_of_child("refused", child, MARKERS)
    for line in problems:
        print(f"  FAIL: {line}")
    if problems:
        return 1
    print("test_refused_threads: each check passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())

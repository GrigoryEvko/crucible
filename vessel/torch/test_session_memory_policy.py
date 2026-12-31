#!/usr/bin/env python3
"""The memory policy of the recording thread from the open of a session to its end (MemoryPolicy of crucible_native.py).

The checks read the policy of the thread from the kernel, in child processes, because a policy belongs to its process:

    session   a session gives its thread MPOL_LOCAL, also while it replays, and the end gives the default policy back
    models    two sessions on one thread close in the order of their open.  The policy stays until the second close
    mode      CrucibleMode has the policy until the exit of its context.  A second entry gives none
    program   a thread that has a policy of its own before the session keeps it, and the session names it

On a host with one memory node, the answer is ONE_NODE, and no session changes the policy.

Usage:
    python test_session_memory_policy.py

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

# The start of each child: the calls of the kernel for the policy of the thread, and the words that a session gives on this
# host.
PRELUDE = """
import ctypes
import platform
import sys
sys.path.insert(0, sys.argv[1])
import torch
torch.set_num_threads(1)
from crucible_mode import CrucibleMode
from crucible_native import CrucibleNative, MemoryPolicy, _DispatchLib, _VesselLib

GET_POLICY, SET_POLICY = {"x86_64": (239, 238), "aarch64": (236, 237)}[platform.machine()]
DEFAULT, PREFERRED, LOCAL = 0, 1, 4
libc = ctypes.CDLL(None, use_errno=True)

def policy():
    word = ctypes.c_int(-1)
    answer = libc.syscall(GET_POLICY, ctypes.byref(word), None, ctypes.c_ulong(0), None, ctypes.c_ulong(0))
    return word.value if answer == 0 else -1

def prefer_first_node():
    nodes = ctypes.c_ulong(1)
    assert libc.syscall(SET_POLICY, PREFERRED, ctypes.byref(nodes), ctypes.c_ulong(64)) == 0

def word_of(session):
    return vessel.memory_policy(session.handle)

dispatch, vessel = _DispatchLib(), _VesselLib()
if policy() != DEFAULT:
    print("skipped: the thread has no readable default policy", flush=True)
    sys.exit(0)
first = dispatch.open_session(0)
given = word_of(first)
dispatch.close_session(first)
held = LOCAL if given is MemoryPolicy.LOCAL else DEFAULT
assert given in (MemoryPolicy.LOCAL, MemoryPolicy.ONE_NODE), given
assert policy() == DEFAULT
"""

SESSION = PRELUDE + """
with CrucibleNative() as session:
    assert session.memory_policy() is given
    source = torch.ones(16)
    for _ in range(32):
        torch.relu(source * 2.0 + 1.0)
        session.flush()
        if session.is_compiled():
            break
    assert session.is_compiled()
    assert policy() == held
assert policy() == DEFAULT
print("the child ended", flush=True)
"""

MODELS = PRELUDE + """
first, second = dispatch.open_session(0), dispatch.open_session(0)
assert word_of(first) is word_of(second) is given
dispatch.close_session(first)
assert policy() == held
assert word_of(second) is given
dispatch.close_session(second)
assert policy() == DEFAULT
print("the child ended", flush=True)
"""

MODE = PRELUDE + """
mode = CrucibleMode()
with mode:
    torch.ones(4) + 1.0
    assert policy() == held
assert policy() == DEFAULT
with mode:
    torch.ones(4) + 1.0
    assert policy() == DEFAULT
    again = vessel.memory_policy(mode._handle)
    assert again is (MemoryPolicy.NOT_JOINED if given is MemoryPolicy.LOCAL else MemoryPolicy.ONE_NODE), again
print("the child ended", flush=True)
"""

PROGRAM = PRELUDE + """
prefer_first_node()
with CrucibleNative() as session:
    wanted = MemoryPolicy.OF_PROGRAM if given is MemoryPolicy.LOCAL else MemoryPolicy.ONE_NODE
    assert session.memory_policy() is wanted
    assert policy() == PREFERRED
assert policy() == PREFERRED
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


def main() -> int:
    """Run each check and report."""
    problems: list[str] = []
    for name, code in (("session", SESSION), ("models", MODELS), ("mode", MODE), ("program", PROGRAM)):
        child = run_child(code)
        if child is None:
            problems.append(f"{name}: the child did not end in {CHILD_SECONDS} s")
        elif child.returncode != 0 or not ("the child ended" in child.stdout or "skipped" in child.stdout):
            problems.append(f"{name}: the child ends with {child.returncode}: {child.stderr[-2000:]!r}")
    for line in problems:
        print(f"  FAIL: {line}")
    if problems:
        return 1
    print("test_session_memory_policy: each check passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())

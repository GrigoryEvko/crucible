#!/usr/bin/env python3
"""A host that refuses memory gives a Python error at the open of a session, and the program goes on.

The open of a session asks the host for address space in this order: 5 MiB of pages for the ring of its Vigil, some GiB
for the window of the allocator of the base at its first block, 176 MiB and the tails for the metadata log, and about
1 GiB for the scratch of the build stage.  Each child of the test loads the libraries first.  Then it lowers its limit
of the address space (RLIMIT_AS), as a batch system does, to a room above the bytes that it maps.  The test makes sure
of these facts:

    refused     a room with no place for the ring, for the window or for the scratch: each open raises
                CrucibleNoMemoryError, which is a MemoryError
    goes on     the ops of the program run with no session, and they give their values
    later       with the limit of before, a later session opens, and its pipeline processes the ops
    enough      a room with a place for each of them opens a session
    log         a room with no place for the metadata log ends the process with the text of the log.  The log gives no
                refusal, so this fact changes with the change that gives it one

The test test_vigil_refused_memory of the C++ tests refuses each part of a Vigil in turn.

Usage:
    python test_refused_memory.py

Exit 0 when each check passes, 1 otherwise.
"""

from __future__ import annotations

import signal
import subprocess
import sys

from child_runner import run_children, problems_of_child, words_of_code

# The rooms of the address space in MiB.  The first one is less than the pages of the slots of one ring.  The second one
# holds the ring and no window.  The third one holds the window and the log, and no scratch.
REFUSED_ROOMS = (4, 256, 4000)
ENOUGH_ROOM = 4600
ROOM_WITH_NO_LOG = 3500

# The lines of the children, in the order of the facts.
REFUSED_MARKERS = ("each open raised CrucibleNoMemoryError", "the ops give their values with no session",
                   "a later session processed its ops")
ENOUGH_MARKERS = ("the open gave a session",)
LOG_MARKER = "the limit stands"
LOG_TEXT = "the host reserves the address space of the records of the metadata log"

PRELUDE = """
import pathlib
import resource
import sys
sys.path.insert(0, sys.argv[1])
import torch
torch.set_num_threads(1)
torch.set_num_interop_threads(1)
from crucible_native import _DispatchLib, _VesselLib, CrucibleNative, CrucibleNoMemoryError

def mapped_bytes():
    pages = int(pathlib.Path("/proc/self/statm").read_text().split()[0])
    return pages * resource.getpagesize()

torch.relu(torch.ones(16) * 2.0 + 1.0)
# The open loads the two libraries, and a loaded library maps nothing again.
loaded = (_DispatchLib(None), _VesselLib(None))
resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
soft, hard = resource.getrlimit(resource.RLIMIT_AS)

def leave_room(mebibytes):
    resource.setrlimit(resource.RLIMIT_AS, (mapped_bytes() + (mebibytes << 20), hard))
"""

REFUSED = PRELUDE + f"""
refused_opens = 0
for room in {REFUSED_ROOMS!r}:
    leave_room(room)
    try:
        with CrucibleNative():
            print("the open gave a session with a room of", room, "MiB", flush=True)
    except CrucibleNoMemoryError as error:
        refused_opens += isinstance(error, MemoryError)
if refused_opens == {len(REFUSED_ROOMS)}:
    print({REFUSED_MARKERS[0]!r}, flush=True)
if torch.relu(torch.ones(16) * 2.0 + 1.0).sum().item() == 48.0:
    print({REFUSED_MARKERS[1]!r}, flush=True)
resource.setrlimit(resource.RLIMIT_AS, (soft, hard))
with CrucibleNative() as session:
    torch.relu(torch.ones(16) * 2.0 + 1.0)
    session.flush()
print({REFUSED_MARKERS[2]!r}, flush=True)
"""

ENOUGH = PRELUDE + f"""
leave_room({ENOUGH_ROOM})
with CrucibleNative():
    print({ENOUGH_MARKERS[0]!r}, flush=True)
"""

NO_LOG = PRELUDE + f"""
leave_room({ROOM_WITH_NO_LOG})
print({LOG_MARKER!r}, flush=True)
with CrucibleNative():
    pass
"""


def problems_of_the_log(child: subprocess.CompletedProcess[str] | None) -> list[str]:
    """Give the problems of the child whose metadata log the host refuses: an end with no abort, or with another text."""
    if child is None:
        return ["log: the child did not end in time"]
    if LOG_MARKER not in child.stdout:
        return [f"log: the child does not reach its open: {child.stderr[-2000:]!r}"]
    if child.returncode != -signal.SIGABRT or LOG_TEXT not in child.stderr:
        return [f"log: the child ends with {child.returncode}, and the test expects the abort of the metadata log: "
                f"{child.stderr[-2000:]!r}"]
    return []


def main() -> int:
    """Run each child, print each problem, and give the exit code of the test."""
    refused, enough, no_log = run_children(words_of_code(code) for code in (REFUSED, ENOUGH, NO_LOG))
    problems = (problems_of_child("refused", refused, REFUSED_MARKERS)
                + problems_of_child("enough", enough, ENOUGH_MARKERS) + problems_of_the_log(no_log))
    for line in problems:
        print(f"  FAIL: {line}")
    if problems:
        return 1
    print("test_refused_memory: each check passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())

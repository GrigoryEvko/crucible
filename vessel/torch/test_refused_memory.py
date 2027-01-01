#!/usr/bin/env python3
"""A host that refuses memory gives a Python error at the open of a session, and the program goes on.

The open of a session asks the host for address space in this order: 5 MiB of pages for the ring of its Vigil, some GiB
for the window of the allocator of the base at its first block, 374 MiB for the records and the tails of the metadata
log, and about 1 GiB for the scratch of the build stage.  Each child of the test loads the libraries first.  Then it
lowers its limit of the address space (RLIMIT_AS), as a batch system does, to a room above the bytes that it maps.  The
test makes sure of these facts:

    refused     a room with no place for the ring, for the window, for the log or for the scratch: each open raises
                CrucibleNoMemoryError, which is a MemoryError
    goes on     the ops of the program run with no session, and they give their values
    later       with the limit of before, a later session opens, and its pipeline processes the ops
    enough      a room with a place for each of them opens a session

The test test_vigil_refused_memory of the C++ tests refuses each part of a Vigil in turn.

Usage:
    python test_refused_memory.py

Exit 0 when each check passes, 1 otherwise.
"""

from __future__ import annotations

import sys

from child_runner import run_children, problems_of_child, words_of_code

# The rooms of the address space in MiB.  The first one is less than the pages of the slots of one ring.  The second one
# holds the ring and no window.  The third one holds the window and no log.  The process keeps the window after that
# open, so the fourth room counts above it, and it holds the log and no scratch.
REFUSED_ROOMS = (4, 256, 3500, 800)
ENOUGH_ROOM = 5000

# The lines of the children, in the order of the facts.
REFUSED_MARKERS = ("each open raised CrucibleNoMemoryError", "the ops give their values with no session",
                   "a later session processed its ops")
ENOUGH_MARKERS = ("the open gave a session",)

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


def main() -> int:
    """Run each child, print each problem, and give the exit code of the test."""
    refused, enough = run_children(words_of_code(code) for code in (REFUSED, ENOUGH))
    problems = (problems_of_child("refused", refused, REFUSED_MARKERS)
                + problems_of_child("enough", enough, ENOUGH_MARKERS))
    for line in problems:
        print(f"  FAIL: {line}")
    if problems:
        return 1
    print("test_refused_memory: each check passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())

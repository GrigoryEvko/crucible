#!/usr/bin/env python3
"""A session can end inside of a replay, and the replay does not read the ended Vigil.

A forward can hold an operator whose kernel is a function of Python.  A replay
of the forward runs that function, and code of Python can end the session in
it.  A replay opens no nest of the record, so the table of the handles ends the
Vigil at once (vigil_handles.h).  Thus no statement of a replay entry can read
the Vigil after the kernels.

Each case runs in a child interpreter.  The child reads the address of its Vigil
from the slot of the table.  After the end of the session it takes the access
to the pages of the Vigil away, so a later read of them ends the child with a
signal.  A trace function ends the session at the call of the kernel.  It
changes no state of the program that the pins of the plan watch.

    control     a read of the ended Vigil ends the child with SIGSEGV, so the
                other case sees each such read
    replay      the replay goes on after the end: it gives the bits of the eager
                forward with the outcome DONE.  The handle is stale, and the next
                call of the model gives the same bits with no session

Usage:
    python test_end_inside_a_replay.py

Exit 0 when each check passes, 1 otherwise.
"""

from __future__ import annotations

import signal
import sys
from pathlib import Path

# A caller starts this file by its path, so the vessel directory is not always
# on the import path.
sys.path.insert(0, str(Path(__file__).resolve().parent))

from child_runner import problems_of_child, run_children, words_of_code  # noqa: E402

PRELUDE = """
import ctypes
import errno
import sys

sys.path.insert(0, sys.argv[1])

import torch
from torch import nn

torch.set_num_threads(1)
torch.set_num_interop_threads(1)
torch.manual_seed(0)

from crucible_native import CrucibleNative, CrucibleStaleHandleError, ReplayFollow, ReplayOutcome

# The symbol of the table of the handles, and the places of two words of a slot: the handle of the live Vigil and the
# address of its recorder, which is the first part of the Vigil (VigilSlot of vigil_slots.h).
TABLE = "_ZN8crucible6vessel13vigil_handlesB12process_wideE"
SLOT_BYTES, SLOT_MASK, RECORDER_PLACE = 64, 63, 32
# The whole pages of a Vigil, which has more than 80 KiB.
PAGE_BYTES, VIGIL_BYTES = 4096, 80 * 1024
NO_ACCESS, READ_AND_WRITE = 0, 3

LIBRARY = torch.library.Library("crucible_ends", "DEF")
LIBRARY.define("scaled(Tensor source) -> Tensor")

def scale(source):
    return source * 2.0

LIBRARY.impl("scaled", scale, "CPU")

class Net(nn.Module):
    def __init__(self):
        super().__init__()
        self.weight = nn.Parameter(torch.rand(8, 8))

    def forward(self, source):
        # The read of scale shows the code of the kernel to the pins of a plan.
        return torch.relu(torch.ops.crucible_ends.scaled(source @ self.weight * bool(scale)))

def pages_of_vigil(ctx):
    table = ctypes.addressof(ctypes.c_char.in_dll(ctypes.CDLL(ctx._dispatch._lib.path), TABLE))
    slot = table + SLOT_BYTES * (ctx._handle & SLOT_MASK)
    assert ctypes.c_uint64.from_address(slot).value == ctx._handle, "the first word of a slot is its live handle"
    vigil = ctypes.c_uint64.from_address(slot + RECORDER_PLACE).value
    first = (vigil + PAGE_BYTES - 1) // PAGE_BYTES * PAGE_BYTES
    return first, (vigil + VIGIL_BYTES - first) // PAGE_BYTES * PAGE_BYTES

def set_access(pages, access):
    libc = ctypes.CDLL(None, use_errno=True)
    first, count = pages
    status = libc.mprotect(ctypes.c_void_p(first), ctypes.c_size_t(count), access)
    # The allocator can give the pages back to the kernel, and then no read of them works either.
    assert status == 0 or ctypes.get_errno() == errno.ENOMEM, "the kernel takes the access to the pages away"

def warm_up(ctx, model, source):
    # The first calls of a plan are follows, which run an eager forward too, and no later call is one.
    ctx.enable_region_replay(model, ReplayFollow(every=1 << 30))
    for _ in range(16):
        model(source)
        ctx.flush()
        if ctx.replay_outcomes[ReplayOutcome.DONE] > 1:
            return True
    return False

model = Net().eval()
source = torch.rand(4, 8)
"""

CONTROL = PRELUDE + """
with torch.no_grad():
    ctx = CrucibleNative().__enter__()
    print(f"the forward replays: {warm_up(ctx, model, source)}", flush=True)
    pages = pages_of_vigil(ctx)
    print(f"a live Vigil has bytes: {len(ctypes.string_at(pages[0], pages[1])) == pages[1]}", flush=True)
    ctx.detach()
    set_access(pages, NO_ACCESS)
    print("the session ended", flush=True)
    ctypes.string_at(pages[0], 1)
print("the read of the ended Vigil gave a byte", flush=True)
"""

REPLAY = PRELUDE + """
ended = []

def end_at_the_kernel(frame, event, _argument):
    if event == "call" and frame.f_code is scale.__code__:
        sys.settrace(None)
        pages, handle = pages_of_vigil(ctx), ctx._handle
        ctx.detach()
        set_access(pages, NO_ACCESS)
        ended.append((pages, handle))

with torch.no_grad():
    eager = model(source)
    ctx = CrucibleNative().__enter__()
    print(f"the forward replays: {warm_up(ctx, model, source)}", flush=True)
    vessel, before = ctx._vessel, ctx.replay_outcomes[ReplayOutcome.DONE]
    sys.settrace(end_at_the_kernel)
    result = model(source)
    sys.settrace(None)
    print(f"the session ended inside of the call: {len(ended) == 1}", flush=True)
    print(f"the call was a replay: {ctx.replay_outcomes[ReplayOutcome.DONE] == before + 1}", flush=True)
    print(f"the replay gives the bits of eager: {torch.equal(result, eager)}", flush=True)
    for pages, handle in ended:
        set_access(pages, READ_AND_WRITE)
        try:
            vessel.status(handle)
            print("the handle of the ended Vigil is live", flush=True)
        except CrucibleStaleHandleError:
            print("the handle is stale", flush=True)
    print(f"the next call gives the same bits: {torch.equal(model(source), eager)}", flush=True)
print("the child ended", flush=True)
"""

# The lines that a child must print.
CONTROL_LINES = ("the forward replays: True", "a live Vigil has bytes: True", "the session ended")
REPLAY_LINES = ("the forward replays: True", "the session ended inside of the call: True", "the call was a replay: True",
                "the replay gives the bits of eager: True", "the handle is stale",
                "the next call gives the same bits: True", "the child ended")


def main() -> int:
    """Run both children and report."""
    control, replay = run_children([words_of_code(CONTROL), words_of_code(REPLAY)])
    problems = problems_of_child("replay", replay, REPLAY_LINES)
    printed = control.stdout if control is not None else ""
    problems += [f"control: the child did not print '{line}'" for line in CONTROL_LINES if line not in printed]
    if control is None or control.returncode != -signal.SIGSEGV:
        code = None if control is None else control.returncode
        problems.append(f"control: a read of the ended Vigil gives the exit code {code}, not {-signal.SIGSEGV}")
    for line in problems:
        print(f"  FAIL: {line}")
    if problems:
        return 1
    print("test_end_inside_a_replay: a replay does not read the Vigil that ended inside of it")
    return 0


if __name__ == "__main__":
    sys.exit(main())

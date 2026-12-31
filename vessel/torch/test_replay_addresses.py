#!/usr/bin/env python3
"""A read of the addresses of the replay gives each address of the current op in one call, or a Python error.

crucible_op_addresses gives the address of the slot of each input and each
output of the current op of a compiled replay, with their counts, in one
call.  A Vigil that records has no such address.  The call comes from
Python, which is outside the program, so the entry gives a status and writes
nothing: NOT_REPLAYING while the Vigil records, and REFUSED for a block that
breaks its rule.  Python raises CrucibleNotReplayingError and ValueError for
them.

Each check runs in a child process, because the defect that it finds ends the
process:

    record    op_addresses of a session that records raises
              CrucibleNotReplayingError, and the session then replays its
              loop.  Then op_addresses gives the inputs and the outputs of a
              matched op in the middle of the region, a block with a capacity
              of 0 gives the same counts and writes no address, and a capacity
              above 0 with a null array raises ValueError.  A second
              thread that reads through the same wrapper has its own kept
              block, its read raises CrucibleWrongThreadError, and the
              thread that holds the Vigil reads its own addresses again.
              The session replays on
    storage   the first read of a replay takes the block of the pool.  With no
              room for it in the address space, op_addresses raises
              CrucibleNoMemoryError, and the session replays on with the
              values of an eager run.  With room again, the next read gives
              the addresses

Usage:
    python test_replay_addresses.py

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

# The most seconds of the child.
CHILD_SECONDS = 600

# The name of the error of a read of an address while the Vigil records.
NOT_REPLAYING_ERROR = "CrucibleNotReplayingError"

# The name of the error of a block that breaks its rule, such as a capacity
# above 0 with a null array: the entry gives REFUSED.
REFUSED_ERROR = "ValueError"

# The name of the error of a read on a thread that does not hold the Vigil.
WRONG_THREAD_ERROR = "CrucibleWrongThreadError"

# The name of the error of a read for whose pool the host has no memory.
NO_MEMORY_ERROR = "CrucibleNoMemoryError"

# Each child prints the name of the class of each error, so that it runs on a
# module with no such class too.  The loop flushes after each iteration, so its
# replay does not depend on the speed of the background thread.
RECORD = """
import sys
sys.path.insert(0, sys.argv[1])
import ctypes
import threading
import torch
torch.set_num_threads(1)
torch.set_num_interop_threads(1)
from crucible_native import CrucibleNative, CrucibleOpAddresses, check_handle_status

def counts_only(vessel, handle):
    block = CrucibleOpAddresses()
    check_handle_status(vessel._lib.crucible_op_addresses(handle, ctypes.byref(block)), "crucible_op_addresses")
    return (block.num_inputs, block.num_outputs)

def null_array(vessel, handle):
    block = CrucibleOpAddresses(input_capacity=1)
    check_handle_status(vessel._lib.crucible_op_addresses(handle, ctypes.byref(block)), "crucible_op_addresses")

def report(name, call):
    try:
        call()
    except Exception as error:
        print(f"{name}: {type(error).__name__}", flush=True)
    else:
        print(f"{name}: no error", flush=True)

with CrucibleNative() as ctx:
    vessel = ctx._live_vessel()
    report("op_addresses while the Vigil records", lambda: vessel.op_addresses(ctx._handle))
    source = torch.ones(16)
    replays = False
    for _ in range(32):
        torch.relu(source * 2.0 + 1.0)
        ctx.flush()
        if ctx.is_compiled():
            replays = True
            break
    print(f"the session replays after the refusals: {replays}", flush=True)
    if replays:
        # One replayed iteration, then the first op of the next one, so the
        # current op of the replay is a matched op in the middle of the region.
        torch.relu(source * 2.0 + 1.0)
        scaled = source * 2.0
        addresses = vessel.op_addresses(ctx._handle)
        counts = (len(addresses.inputs), len(addresses.outputs))
        print(f"the op has inputs and outputs: {counts[0] >= 1 and counts[1] >= 1}", flush=True)
        print(f"a capacity of 0 gives the counts: {counts_only(vessel, ctx._handle) == counts}", flush=True)
        report("a null array with a capacity of 1", lambda: null_array(vessel, ctx._handle))
        # A second thread reads through the same wrapper.  This thread holds
        # the Vigil, so the read of the other thread is refused.  The other
        # thread has its own kept block, and this thread reads its own
        # addresses again from its own block.
        own_block = vessel._address_block()
        other = {}

        def read_on_other_thread():
            other["block"] = vessel._address_block()
            try:
                vessel.op_addresses(ctx._handle)
            except Exception as error:
                other["error"] = type(error).__name__

        thread = threading.Thread(target=read_on_other_thread)
        thread.start()
        thread.join()
        print(f"the other thread has its own block: {other['block'][2] is not own_block[2]}", flush=True)
        print(f"the read of the other thread: {other.get('error', 'no error')}", flush=True)
        kept = ([address or 0 for address in own_block[0][:counts[0]]],
                [address or 0 for address in own_block[1][:counts[1]]])
        print(f"the arrays of this thread hold its addresses: {kept == (addresses.inputs, addresses.outputs)}",
              flush=True)
        print(f"this thread reads its own addresses again: "
              f"{vessel.op_addresses(ctx._handle) == addresses and vessel._address_block() is own_block}",
              flush=True)
        torch.relu(scaled + 1.0)
        print(f"the session replays after the reads: {ctx.is_compiled()}", flush=True)
print("the child ended", flush=True)
"""

# Each tensor of the loop has 32 MiB, so the pool is past the room of 8 MiB that
# the child leaves for one read.  The limit stands for the read alone: the kernels of
# the loop take their own blocks.
STORAGE = """
import os
import sys
sys.path.insert(0, sys.argv[1])
# With the tensors in the heap of Crucible, the memory of an ended tensor gives the pool its room under the limit.
os.environ.pop("CRUCIBLE_TENSOR_MEMORY", None)
import resource
import torch
torch.set_num_threads(1)
torch.set_num_interop_threads(1)
from crucible_native import CrucibleNative

def mapped_bytes():
    with open("/proc/self/statm", encoding="ascii") as statm:
        return int(statm.read().split()[0]) * resource.getpagesize()

def error_of(call):
    try:
        call()
    except Exception as error:
        return type(error).__name__
    return "no error"

source = torch.ones(1 << 23)
eager = torch.relu(source * 2.0 + 1.0)
with CrucibleNative() as ctx:
    vessel = ctx._live_vessel()
    for _ in range(32):
        torch.relu(source * 2.0 + 1.0)
        ctx.flush()
        if ctx.is_compiled():
            break
    print(f"the session replays: {ctx.is_compiled()}", flush=True)
    torch.relu(source * 2.0 + 1.0)
    scaled = source * 2.0
    soft, hard = resource.getrlimit(resource.RLIMIT_AS)
    resource.setrlimit(resource.RLIMIT_AS, (mapped_bytes() + (8 << 20), hard))
    refused = error_of(lambda: vessel.op_addresses(ctx._handle))
    resource.setrlimit(resource.RLIMIT_AS, (soft, hard))
    print(f"a read with no room for the pool: {refused}", flush=True)
    result = torch.relu(scaled + 1.0)
    print(f"the session replays after the refusal: {ctx.is_compiled()}", flush=True)
    source * 2.0
    addresses = vessel.op_addresses(ctx._handle)
    print(f"a read with room gives the addresses: {ctx.is_compiled() and all(addresses.outputs)}", flush=True)
print(f"the replay gives the values of the eager run: {torch.equal(result, eager)}", flush=True)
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


def check_child(name: str, code: str, markers: tuple[str, ...]) -> list[str]:
    """Run CODE in a child, and give a line for each marker that it does not print and for a bad end."""
    child = run_child(code)
    if child is None:
        return [f"{name}: the child did not end in {CHILD_SECONDS} s"]
    problems: list[str] = []
    if child.returncode != 0:
        problems.append(f"{name}: the child ends with {child.returncode}: {child.stderr[-2000:]!r}")
    problems.extend(f"{name}: the child does not print {marker!r}: {child.stdout!r}"
                    for marker in markers if marker not in child.stdout)
    return problems


def main() -> int:
    """Run each check and report."""
    problems = check_child("record", RECORD,
                           (f"op_addresses while the Vigil records: {NOT_REPLAYING_ERROR}",
                            "the session replays after the refusals: True",
                            "the op has inputs and outputs: True",
                            "a capacity of 0 gives the counts: True",
                            f"a null array with a capacity of 1: {REFUSED_ERROR}",
                            "the other thread has its own block: True",
                            f"the read of the other thread: {WRONG_THREAD_ERROR}",
                            "the arrays of this thread hold its addresses: True",
                            "this thread reads its own addresses again: True",
                            "the session replays after the reads: True", "the child ended"))
    problems += check_child("storage", STORAGE,
                            ("the session replays: True",
                             f"a read with no room for the pool: {NO_MEMORY_ERROR}",
                             "the session replays after the refusal: True",
                             "a read with room gives the addresses: True",
                             "the replay gives the values of the eager run: True", "the child ended"))
    for line in problems:
        print(f"  FAIL: {line}")
    if problems:
        return 1
    print("test_replay_addresses: each check passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())

#!/usr/bin/env python3
"""The open and the close of a session through the dispatch library, and the one table of the handles.

The checks run in child processes, so that a refusal that ends the process
ends only the child:

    table     the symbol of the table of the handles (vigil_handles.h) has one
              address in the vessel library and in the dispatch library.  A
              session that the dispatch library opens has a handle that the
              vessel library reads, and after the close of the dispatch
              library the vessel library finds it stale.  A Vigil that the
              vessel library creates is a context that the dispatch library
              takes, and after its end the dispatch library finds it stale
    refused   an open on a second thread, while the main thread holds a
              Vigil, stops at the create with WRONG_THREAD and names that
              step.  It writes the handle 0, and it leaves no TLS state and no
              attached allocator on that thread.  After the close of the main
              thread, the same thread opens and closes a session, and the CPU
              allocator of PyTorch is the prior one again
    teardown  the Python teardown turns the dispatch key off before the close
              clears the TLS state.  An op between the two runs eagerly: the
              replay does not diverge, while the same op with the key on
              diverges it.  After the close, the op runs eagerly too

Usage:
    python test_session_lifecycle.py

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

# The start of each child: the import path, and a loop that replays.  The loop
# flushes after each iteration, so its replay does not depend on the speed of
# the background thread.
PRELUDE = """
import ctypes
import sys
import threading
sys.path.insert(0, sys.argv[1])
import torch
torch.set_num_threads(1)
torch.set_num_interop_threads(1)
from crucible_native import (CrucibleNative, CrucibleSession, CrucibleStaleHandleError, HandleStatus, SessionOption,
                             SessionStep, TlsMode, _DispatchLib, _VesselLib)

def give_loop(ctx):
    source = torch.ones(16)
    for _ in range(32):
        torch.relu(source * 2.0 + 1.0)
        ctx.flush()
        if ctx.is_compiled():
            return True
    return False

def run_on_a_thread(body):
    thread = threading.Thread(target=body)
    thread.start()
    thread.join()

def is_stale(read):
    try:
        read()
    except CrucibleStaleHandleError:
        return True
    return False
"""

TABLE = PRELUDE + """
SYMBOL = "_ZN8crucible6vessel13vigil_handlesE"
dispatch = _DispatchLib()
vessel = _VesselLib()
addresses = {ctypes.addressof(ctypes.c_char.in_dll(ctypes.CDLL(path), SYMBOL))
             for path in (vessel._lib.path, dispatch._lib.path)}
print(f"the two libraries have one table: {len(addresses) == 1}", flush=True)

session = dispatch.open_session(0)
print(f"the vessel library reads a handle of the dispatch library: {vessel.status(session.handle).pad2 == 0}",
      flush=True)
handle = session.handle
dispatch.close_session(session)
print(f"the vessel library finds it stale after the close: {is_stale(lambda: vessel.status(handle))}", flush=True)

created = vessel.create(dispatch.eager_numerics())
dispatch.set_context(created)
dispatch.set_context(0)
print("the dispatch library takes a handle of the vessel library", flush=True)
vessel.destroy(created)
print(f"the dispatch library finds it stale after its end: {is_stale(lambda: dispatch.set_context(created))}",
      flush=True)
print("the child ended", flush=True)
"""

REFUSED = PRELUDE + """
dispatch = _DispatchLib()
prior = dispatch.cpu_allocator()
held = dispatch.open_session(0)
seen = {}

def open_on_a_thread():
    session = CrucibleSession(handle=7, options=SessionOption.ALLOCATOR | SessionOption.RECORD)
    seen["status"] = dispatch._lib.crucible_dispatch_open_session(ctypes.byref(session))
    seen["step"] = session.step
    seen["handle"] = session.handle
    seen["mode"] = dispatch.get_mode()
    seen["context"] = dispatch._lib.crucible_dispatch_get_tls_context()
    seen["allocator"] = dispatch.cpu_allocator()

run_on_a_thread(open_on_a_thread)
stops_at_create = seen["status"] == HandleStatus.WRONG_THREAD and seen["step"] == SessionStep.CREATE
leaves_nothing = (seen["handle"] == 0 and seen["mode"] == TlsMode.INACTIVE and seen["context"] == 0
                  and seen["allocator"] == prior)
print(f"the open stops at the create: {stops_at_create}", flush=True)
print(f"the failed open leaves nothing: {leaves_nothing}", flush=True)
dispatch.close_session(held)

def open_and_close_on_a_thread():
    session = dispatch.open_session(SessionOption.ALLOCATOR | SessionOption.RECORD)
    seen["attached"] = dispatch.cpu_allocator() == dispatch.generation_allocator()
    dispatch.close_session(session)
    seen["after"] = dispatch.cpu_allocator()
    seen["cleared"] = dispatch.get_mode() == TlsMode.INACTIVE and dispatch._lib.crucible_dispatch_get_tls_context() == 0

run_on_a_thread(open_and_close_on_a_thread)
print(f"a later open attaches the allocator: {seen['attached']}", flush=True)
print(f"its close puts the prior allocator back and clears the TLS state: "
      f"{seen['after'] == prior and seen['cleared']}", flush=True)
print("the child ended", flush=True)
"""

TEARDOWN = PRELUDE + """
def replay_state(ctx):
    status = ctx.status()
    return (status.is_compiled, status.compiled_iterations, status.diverged_count)

def other_op():
    return torch.arange(7.0) * 3.0

ctx = CrucibleNative().__enter__()
print(f"the session replays: {give_loop(ctx)}", flush=True)
before = replay_state(ctx)
other_op()
print(f"the op with the key on diverges the replay: {replay_state(ctx)[2] > before[2]}", flush=True)
print(f"the session replays again: {give_loop(ctx)}", flush=True)
handle = ctx._handle
before = replay_state(ctx)
ctx._release_python_state()
result = other_op()
print(f"the op between the teardown and the close runs eagerly: {torch.equal(result, torch.arange(7.0) * 3.0)}",
      flush=True)
print(f"the TLS state keeps the handle until the close: {ctx._dispatch._lib.crucible_dispatch_get_tls_context() == handle}",
      flush=True)
print(f"the op does not reach the Vigil: {replay_state(ctx) == before}", flush=True)
ctx._close_session()
ctx._active = False
print(f"the close clears the TLS state: {ctx._dispatch._lib.crucible_dispatch_get_tls_context() == 0}", flush=True)
print(f"the op after the close runs eagerly: {torch.equal(other_op(), torch.arange(7.0) * 3.0)}", flush=True)
print(f"the handle is stale after the close: {is_stale(lambda: ctx._live_vessel().status(handle))}", flush=True)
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


def check_child(problems: list[str], name: str, code: str, *markers: str) -> None:
    """Expect the child of CODE to exit with 0 and to print each of MARKERS."""
    child = run_child(code)
    if child is None:
        problems.append(f"{name}: the child did not end in {CHILD_SECONDS} s")
        return
    if child.returncode != 0:
        problems.append(f"{name}: the child ends with {child.returncode}: {child.stderr[-2000:]!r}")
    for marker in markers:
        if marker not in child.stdout:
            problems.append(f"{name}: the child does not print {marker!r}: {child.stdout!r}")


def main() -> int:
    """Run each check and report."""
    problems: list[str] = []
    check_child(problems, "table", TABLE, "the two libraries have one table: True",
                "the vessel library reads a handle of the dispatch library: True",
                "the vessel library finds it stale after the close: True",
                "the dispatch library takes a handle of the vessel library",
                "the dispatch library finds it stale after its end: True", "the child ended")
    check_child(problems, "refused", REFUSED, "the open stops at the create: True",
                "the failed open leaves nothing: True", "a later open attaches the allocator: True",
                "its close puts the prior allocator back and clears the TLS state: True", "the child ended")
    check_child(problems, "teardown", TEARDOWN, "the session replays: True",
                "the op with the key on diverges the replay: True", "the session replays again: True",
                "the op between the teardown and the close runs eagerly: True",
                "the TLS state keeps the handle until the close: True", "the op does not reach the Vigil: True",
                "the close clears the TLS state: True", "the op after the close runs eagerly: True",
                "the handle is stale after the close: True", "the child ended")
    for line in problems:
        print(f"  FAIL: {line}")
    if problems:
        return 1
    print("test_session_lifecycle: each check passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())

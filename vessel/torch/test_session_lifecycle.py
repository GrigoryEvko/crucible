#!/usr/bin/env python3
"""The open and the close of a session through the dispatch library, and the one table of the handles.

The checks run in child processes, so that a refusal that ends the process
ends only the child:

    shared    the vessel library, the dispatch library and the replay module
              each link the base.  Each process-wide object that two of them
              define has one address in the process.  The root of the
              allocator, the heap cell of a thread, the row table of the fork
              hooks and the table of the handles (vigil_handles.h) are such
              objects, so the process has one heap and one set of fork
              hooks.  The replay module defines no part of the allocator
    table     a session that the dispatch library opens has a handle that the
              vessel library reads, and after the close of the dispatch
              library the vessel library finds it stale.  A Vigil that the
              vessel library creates is a context that the dispatch library
              takes, and after its end the dispatch library finds it stale
    refused   an open on a second thread, while the main thread holds a
              Vigil, stops at the create with WRONG_THREAD and names that
              step.  It writes the handle 0, and it leaves no TLS state on
              that thread.  After the close of the main thread, the same
              thread opens a session, and its close clears the TLS state
    teardown  the Python teardown turns the dispatch key off before the close
              clears the TLS state.  An op between the two runs eagerly: the
              replay does not diverge, while the same op with the key on
              diverges it.  After the close, the op runs eagerly too
    interrupted
              an error at each place of the start and of the end of a session
              where Python can run a signal handler leaves no part of the
              session behind: no wrap, no hook, no key, no TLS state and no
              live Vigil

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
import os
import sys
import threading
sys.path.insert(0, sys.argv[1])
import torch
torch.set_num_threads(1)
torch.set_num_interop_threads(1)
from crucible_native import (CrucibleNative, CrucibleSession, CrucibleStaleHandleError, HandleStatus, SessionOption,
                             SessionStep, TlsMode, _DispatchLib, _VesselLib, configuration_of)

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

SHARED = PRELUDE + """
import subprocess

def process_wide_names(path):
    # CRUCIBLE_PROCESS_WIDE of foundation/Platform.h puts this ABI tag into the name of each marked object.
    table = subprocess.run(["nm", "--dynamic", "--defined-only", "--format=posix", path], capture_output=True, text=True,
                           check=True).stdout
    return {line.split()[0] for line in table.splitlines() if "B12process_wide" in line.split()[0]}

dispatch = _DispatchLib()
paths = {"vessel": _VesselLib()._lib.path, "dispatch": dispatch._lib.path, "replay": dispatch.replay_module().__file__}
names = {library: process_wide_names(path) for library, path in paths.items()}
libraries = {library: ctypes.CDLL(path) for library, path in paths.items()}
addresses = {}
for library, defined in names.items():
    for name in defined:
        addresses.setdefault(name, []).append(ctypes.addressof(ctypes.c_char.in_dll(libraries[library], name)))
split = sorted(name for name, places in addresses.items() if len(set(places)) != 1)
print(f"the objects with two addresses: {split}", flush=True)
both = names["vessel"] & names["dispatch"]
for word in ("11alloc_root_B", "9tls_heap_B", "9fork_doorB", "13vigil_handlesB"):
    print(f"the two libraries define {word}: {sum(word in name for name in both)}", flush=True)
allocator = sorted(name for name in names["replay"] if name.startswith("_ZN10foundation5alloc"))
print(f"the parts of the allocator in the replay module: {allocator}", flush=True)
print("the child ended", flush=True)
"""

TABLE = PRELUDE + """
dispatch = _DispatchLib()
vessel = _VesselLib()
session = dispatch.open_session(0)
print(f"the vessel library reads a handle of the dispatch library: {vessel.status(session.handle).is_compiled == 0}",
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
held = dispatch.open_session(0)
seen = {}

def open_on_a_thread():
    session = CrucibleSession(handle=7, options=SessionOption.RECORD,
                              configuration=ctypes.pointer(configuration_of(os.environ)))
    seen["status"] = dispatch._lib.crucible_dispatch_open_session(ctypes.byref(session))
    seen["step"] = session.step
    seen["handle"] = session.handle
    seen["mode"] = dispatch.get_mode()
    seen["context"] = dispatch._lib.crucible_dispatch_get_tls_context()

run_on_a_thread(open_on_a_thread)
stops_at_create = seen["status"] == HandleStatus.WRONG_THREAD and seen["step"] == SessionStep.CREATE
leaves_nothing = seen["handle"] == 0 and seen["mode"] == TlsMode.INACTIVE and seen["context"] == 0
print(f"the open stops at the create: {stops_at_create}", flush=True)
print(f"the failed open leaves nothing: {leaves_nothing}", flush=True)
dispatch.close_session(held)

def open_and_close_on_a_thread():
    session = dispatch.open_session(SessionOption.RECORD)
    seen["recording"] = dispatch.get_mode() == TlsMode.RECORD
    dispatch.close_session(session)
    seen["cleared"] = dispatch.get_mode() == TlsMode.INACTIVE and dispatch._lib.crucible_dispatch_get_tls_context() == 0

run_on_a_thread(open_and_close_on_a_thread)
print(f"a later open records: {seen['recording']}", flush=True)
print(f"its close clears the TLS state: {seen['cleared']}", flush=True)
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

INTERRUPTED = PRELUDE + """
import torch.optim.optimizer as optimizers
from crucible_native import attach

class Stop(Exception):
    pass

# The functions of the start and of the end of a session.  Python runs a signal handler at the start of a function and
# after a call of a function of C.
PARTS = frozenset({"attach", "bind", "track_modules", "open_session", "_check", "check_handle_status", "close_session",
                   "_wrap_tensor_backward", "_teardown", "_release_python_state", "_close_session", "_mark_step",
                   "_disarm_backward_serialisation", "_restore_tensor_backward", "_restore_forwards", "_remove_hooks",
                   "_drop_session_forward", "_live_forwards", "__enter__", "__exit__", "detach", "_end_recording",
                   "flush", "tell"})
# The steps that each start and each end of a session runs.  An error must come in each one.
STEPS = frozenset({"open_session", "__enter__", "_wrap_tensor_backward", "detach", "_teardown", "_release_python_state",
                   "_restore_tensor_backward", "_end_recording", "_close_session", "close_session"})
BACKWARD = torch.Tensor.backward
KEY = torch._C.DispatchKey.Crucible
left = [0]
reached = set()
model = torch.nn.Sequential(torch.nn.Linear(4, 4), torch.nn.ReLU())
dispatch = _DispatchLib()

def raise_at_the_place(frame, event, _value):
    if event in ("call", "c_return") and frame.f_code.co_name in PARTS:
        left[0] -= 1
        if left[0] == 0:
            reached.add(frame.f_code.co_name)
            raise Stop

def open_on_a_thread(refused):
    try:
        dispatch.close_session(dispatch.open_session(0))
    except Exception as error:
        refused.append(type(error).__name__)

def leftovers():
    refused = []
    run_on_a_thread(lambda: open_on_a_thread(refused))
    found = {
        "a wrapped Tensor.backward": torch.Tensor.backward is not BACKWARD,
        "the dispatch key": torch._C._dispatch_tls_is_dispatch_key_included(KEY),
        "the TLS mode": dispatch.get_mode() != TlsMode.INACTIVE,
        "the TLS context": dispatch._lib.crucible_dispatch_get_tls_context() != 0,
        "a forward of the session": "forward" in vars(model),
        "a scope hook": any(module._forward_pre_hooks for module in model.modules()),
        "a step hook": bool(optimizers._global_optimizer_post_hooks),
        f"a live Vigil {refused}": bool(refused),
    }
    return [name for name, is_left in found.items() if is_left]

place, is_stopped, problems = 0, True, []
while is_stopped and place < 2000:
    place, is_stopped, session = place + 1, False, None
    left[0] = place
    sys.setprofile(raise_at_the_place)
    try:
        session = attach(model)
        session.detach()
    except Stop:
        is_stopped = True
    finally:
        sys.setprofile(None)
    if session is not None:
        session.detach()
    if left_behind := leftovers():
        problems.append((place, left_behind))
        print(f"an error at the place {place} leaves {left_behind}", flush=True)
        break
print(f"the steps with no error: {sorted(STEPS - reached)}", flush=True)
print(f"no error leaves a part of the session: {not problems}", flush=True)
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
    check_child(problems, "shared", SHARED, "the objects with two addresses: []",
                "the two libraries define 11alloc_root_B: 1", "the two libraries define 9tls_heap_B: 1",
                "the two libraries define 9fork_doorB: 1", "the two libraries define 13vigil_handlesB: 1",
                "the parts of the allocator in the replay module: []", "the child ended")
    check_child(problems, "table", TABLE,
                "the vessel library reads a handle of the dispatch library: True",
                "the vessel library finds it stale after the close: True",
                "the dispatch library takes a handle of the vessel library",
                "the dispatch library finds it stale after its end: True", "the child ended")
    check_child(problems, "refused", REFUSED, "the open stops at the create: True",
                "the failed open leaves nothing: True", "a later open records: True",
                "its close clears the TLS state: True", "the child ended")
    check_child(problems, "teardown", TEARDOWN, "the session replays: True",
                "the op with the key on diverges the replay: True", "the session replays again: True",
                "the op between the teardown and the close runs eagerly: True",
                "the TLS state keeps the handle until the close: True", "the op does not reach the Vigil: True",
                "the close clears the TLS state: True", "the op after the close runs eagerly: True",
                "the handle is stale after the close: True", "the child ended")
    check_child(problems, "interrupted", INTERRUPTED, "the steps with no error: []",
                "no error leaves a part of the session: True", "the child ended")
    for line in problems:
        print(f"  FAIL: {line}")
    if problems:
        return 1
    print("test_session_lifecycle: each check passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())

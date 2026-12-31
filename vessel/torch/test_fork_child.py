#!/usr/bin/env python3
"""A child of a fork waits for no thread of its parent.

A data loader of PyTorch forks, and its child has a copy of the session with no
background thread.  The cases:

    flush      the child runs an op and flushes.  The flush raises an error at once
    export     the same for the export of the trace, which flushes first
    parent     the session of the parent goes on after the fork

Each child has a limit, and the kernel ends a child that waits past it.

Usage:
    python test_fork_child.py [CASE ...]

Exit 0 when each case passes, 1 otherwise.
"""

from __future__ import annotations

import os
import signal
import sys
import tempfile
from collections.abc import Callable
from pathlib import Path

import torch

sys.path.insert(0, str(Path(__file__).resolve().parent))

from case_runner import run_cases
from crucible_native import FLUSH_NOT_COMPLETE, CrucibleNative

# One intra-op thread and one inter-op thread, as in each vessel test.
torch.set_num_threads(1)
torch.set_num_interop_threads(1)

# A child that waits for nothing ends in some milliseconds.
LIMIT_SECONDS = 20


def exit_code_of_child(call: Callable[[], object]) -> int:
    """Fork, run an op and CALL in the child, and give its exit code: 0 when CALL raises the error of the flush."""
    child = os.fork()
    if child == 0:
        code = 1
        try:
            signal.signal(signal.SIGALRM, signal.SIG_DFL)
            signal.alarm(LIMIT_SECONDS)
            # An op that the parent never ran, so the session records it and replays nothing.
            torch.ones(3).mul_(2)
            call()
        except RuntimeError as error:
            code = 0 if str(error) == FLUSH_NOT_COMPLETE else 2
        finally:
            os._exit(code)
    return os.waitstatus_to_exitcode(os.waitpid(child, 0)[1])


def judge_child(name: str) -> list[str]:
    """Run an op, flush it, and let a child flush or export its own op."""
    with tempfile.TemporaryDirectory() as directory, CrucibleNative() as ctx:
        trace = Path(directory) / "child.crtrace"
        torch.ones(2).add_(1)
        ctx.flush()
        calls: dict[str, Callable[[], object]] = {
            "flush": ctx.flush,
            "export": lambda: ctx.export_trace(str(trace)),
        }
        code = exit_code_of_child(calls[name])
        has_written = trace.exists()
    problems = [] if code == 0 else [f"the child ends with {code}, and {-signal.SIGALRM} is a wait past the limit"]
    return problems + (["the child wrote a trace whose ops no thread processed"] if has_written else [])


def judge_parent() -> list[str]:
    """Flush in the parent after a child ended."""
    with CrucibleNative() as ctx:
        torch.ones(2).add_(1)
        code = exit_code_of_child(ctx.flush)
        torch.ones(2).add_(1)
        ctx.flush()
    return [] if code == 0 else [f"the child ends with {code}"]


CASES: dict[str, Callable[[], list[str]]] = {
    "flush": lambda: judge_child("flush"),
    "export": lambda: judge_child("export"),
    "parent": judge_parent,
}

if __name__ == "__main__":
    sys.exit(run_cases("test_fork_child", CASES, sys.argv[1:], errors=(RuntimeError,)))

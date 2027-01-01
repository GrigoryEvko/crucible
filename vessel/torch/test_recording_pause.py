#!/usr/bin/env python3
"""What a session tells of its recording, and what the recording holds at the end of the session.

The checks:

    end        a session that ends right after a loop with no flush: the
               background processed each forward of the loop before the Vigil
               ended, and the recording lost nothing
    threads    the engine of autograd runs the ops of a deep backward pass on a
               thread of its own, with the state of the session.  These ops run
               eagerly and give the right result, the status counts them, and
               the end of the session writes one line about them
    left out   a session that permits no pause leaves whole iterations out of
               a full recording, and the ring refuses no op, also when the end
               of inference_mode opens the gate of the record again.  The ops
               after a forward that stays out reach the recording of an attached
               session.  A child of a fork shows it, because no stage takes an
               op there

Usage:
    python test_recording_pause.py

Exit 0 when each check passes, 1 otherwise.
"""

from __future__ import annotations

import logging
import os
import sys
from collections.abc import Callable
from pathlib import Path
from typing import Any, NamedTuple

import torch
from torch import nn

sys.path.insert(0, str(Path(__file__).resolve().parent))

from crucible_native import RECORDING_PAUSE_VARIABLE, CrucibleNative, CrucibleSession, CrucibleStatus, attach

# The forwards of a loop, and the ops of each one.  The ring holds 65,536 ops, so the loop leaves some of them in it.
FORWARDS = 3000
OPS_OF_A_FORWARD = 20
# The backward passes inside of one another.  The engine of PyTorch gives the passes past the depth 60 to a thread of
# its own (MAX_DEPTH of torch/csrc/autograd/engine.h).
NESTED_PASSES = 80
# The iterations that a child of a fork runs, and the ops of each one.  They are three times the ops that the ring holds.
OPS_OF_A_LONG_FORWARD = 2000
ITERATIONS_PAST_THE_RING = 100
# The forwards of a child whose session records the ops between them too.  They are more than the ring holds, and the
# ops between them find room in it.
FORWARDS_PAST_THE_RING = 40


class Chain(nn.Module):
    """Some additions in a row."""

    def __init__(self, turns: int) -> None:
        """Keep the count of the additions."""
        super().__init__()
        self.turns = turns

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Add one to the source in each turn."""
        for _ in range(self.turns):
            source = source + 1.0
        return source


class Nested(torch.autograd.Function):
    """The identity, whose backward pass doubles the gradient of a backward pass inside of it."""

    @staticmethod
    def forward(ctx: Any, source: torch.Tensor, passes: int) -> torch.Tensor:
        """Keep the count of the passes that are left."""
        ctx.passes = passes
        return source.view_as(source)

    @staticmethod
    def backward(ctx: Any, gradient: torch.Tensor) -> tuple[torch.Tensor, None]:
        """Run the next pass, and double its gradient."""
        inner = gradient_of_nested(ctx.passes - 1) if ctx.passes > 0 else 1.0
        return gradient * inner * 2.0, None


def gradient_of_nested(passes: int) -> float:
    """The gradient of Nested with that many passes inside of it, which is 2 to the power of passes + 1.

    The call of torch.autograd.grad takes no guard of the session, so the engine is free to use its own threads.
    """
    with torch.enable_grad():
        source = torch.ones((), requires_grad=True)
        (gradient,) = torch.autograd.grad(Nested.apply(source, passes), source)
    return gradient.item()


class Lines(logging.Handler):
    """The text of each record of the log of the session, for the time of a with block."""

    def __init__(self) -> None:
        """Start with no line."""
        super().__init__()
        self.texts: list[str] = []

    def emit(self, record: logging.LogRecord) -> None:
        """Add the text of the record."""
        self.texts.append(record.getMessage())

    def __enter__(self) -> Lines:
        """Take the records of the log."""
        logging.getLogger("crucible_native").addHandler(self)
        return self

    def __exit__(self, *_error: object) -> None:
        """Give the log back."""
        logging.getLogger("crucible_native").removeHandler(self)


class End(NamedTuple):
    """What a session held at its close.

    Attributes:
        status: The status of the Vigil
        is_flushed: True when a flush came between the last op and the close
    """

    status: CrucibleStatus
    is_flushed: bool


def run_to_the_end(body: Callable[[CrucibleNative], None]) -> End:
    """Run the body in a session, and return what the session held at its close."""
    found: list[End] = []
    flushes: list[int] = []
    with CrucibleNative() as ctx, torch.no_grad():
        close = ctx._dispatch.close_session

        def close_after_a_look(session: CrucibleSession) -> None:
            """Read the status, and close the session."""
            found.append(End(ctx.status(), bool(flushes)))
            close(session)

        ctx._dispatch.close_session = close_after_a_look
        body(ctx)
        flush = ctx._vessel.flush

        def flush_and_note(handle: int) -> None:
            """Flush, and keep that a flush came after the body."""
            flush(handle)
            flushes.append(handle)

        ctx._vessel.flush = flush_and_note
    return found[0]


def judge_the_end() -> list[str]:
    """End a session right after a loop, and count the iterations and the losses of its recording."""
    model = Chain(OPS_OF_A_FORWARD).eval()

    def run_the_loop(ctx: CrucibleNative) -> None:
        """Mark each forward, and leave the replay out, so each op goes through the recording."""
        for _ in range(FORWARDS):
            model(torch.zeros(1))
            ctx.mark_iteration()
            if ctx.is_compiled():
                return

    status, is_flushed = run_to_the_end(run_the_loop)
    problems = []
    if not is_flushed or status.ring_size != 0:
        problems.append(f"the session ended with {status.ring_size} ops in the ring, and with a flush: {is_flushed}")
    lost = status.ring_drops + status.metalog_refused_ops + status.metalog_refused_tails
    if lost != 0 or status.limited_pauses != 0 or status.lost_forwards != 0:
        problems.append(f"the recording lost {lost} ops and {status.lost_forwards} forwards, and {status.limited_pauses} "
                        f"pauses reached their limit")
    return problems


def judge_threads() -> list[str]:
    """Run a backward pass inside of many others, and look for the ops of the thread of the engine."""
    problems: list[str] = []

    def run_nested_passes(_ctx: CrucibleNative) -> None:
        """Compare the gradient with its known value."""
        if (found := gradient_of_nested(NESTED_PASSES)) != 2.0 ** (NESTED_PASSES + 1):
            problems.append(f"the nested passes give the gradient {found}")

    with Lines() as lines:
        status = run_to_the_end(run_nested_passes).status
    if status.foreign_ops == 0:
        problems.append("the status counts no op of another thread")
    said = [text for text in lines.texts if f"Another thread ran {status.foreign_ops} ops" in text]
    if len(said) != 1:
        problems.append(f"the log names the ops of the other thread {len(said)} times: {lines.texts}")
    return problems


def fill_in_a_child(ctx: CrucibleNative, model: nn.Module) -> list[str]:
    """Run marked iterations in a child of a fork, whose recording gets no room back, and read the status."""
    problems = []
    for number in range(ITERATIONS_PAST_THE_RING):
        ctx.mark_iteration()
        if model(torch.full((1,), float(number))).item() != number + OPS_OF_A_LONG_FORWARD:
            problems.append(f"the iteration {number} gives a wrong result")
    status = ctx.status()
    if status.ring_drops != 0:
        problems.append(f"the ring refused {status.ring_drops} ops of iterations that the recording took")
    if status.iterations_left_out == 0 or status.recording_pauses != 0:
        problems.append(f"the recording left {status.iterations_left_out} iterations out, and it paused the program "
                        f"{status.recording_pauses} times")
    return problems


def fill_in_inference_mode(ctx: CrucibleNative, model: nn.Module) -> list[str]:
    """Mark each iteration inside of a body of inference_mode, whose end puts back the gate of its start.

    The gate of an iteration that stays out must be closed after that end too, or the full ring refuses its ops.
    """
    for number in range(ITERATIONS_PAST_THE_RING):
        with torch.inference_mode():
            model(torch.full((1,), float(number)))
            ctx.mark_iteration()
    status = ctx.status()
    if status.ring_drops != 0:
        return [f"inference_mode: the recording left {status.iterations_left_out} iterations out, and the ring refused "
                f"{status.ring_drops} ops of them"]
    return [] if status.iterations_left_out != 0 else ["inference_mode: no iteration stays out"]


def read_after_each_forward(ctx: CrucibleNative, model: nn.Module) -> list[str]:
    """Run one op after each forward of an attached model, whose session records the whole program.

    A forward that stays out ends at its exit, so the op after it must reach the ring again.
    """
    ctx.enable_region_replay(model)
    lost = 0
    for number in range(FORWARDS_PAST_THE_RING):
        model(torch.full((1,), float(number)))
        before = ctx.status().ring_size
        torch.ones(3) + 1.0
        lost += ctx.status().ring_size == before
    status = ctx.status()
    if lost != 0 or status.ring_drops != 0:
        return [f"attached: {lost} ops after a forward did not reach the ring, and it refused {status.ring_drops}"]
    return [] if status.iterations_left_out != 0 else ["attached: no forward stays out"]


def judge_left_out() -> list[str]:
    """Permit no pause, and run more iterations than the ring holds in a child of a fork, where no stage runs."""
    model = Chain(OPS_OF_A_LONG_FORWARD).eval()
    failures = []
    os.environ[RECORDING_PAUSE_VARIABLE] = "0"
    try:
        for fill, open_session in ((fill_in_a_child, CrucibleNative), (fill_in_inference_mode, CrucibleNative),
                                   (read_after_each_forward, lambda: attach(model))):
            with open_session() as ctx, torch.no_grad():
                child = os.fork()
                if child == 0:
                    problems = fill(ctx, model)
                    print("".join(f"  in the child: {problem}\n" for problem in problems), end="", flush=True)
                    os._exit(int(bool(problems)))
                _, code = os.waitpid(child, 0)
            if code != 0:
                failures.append(f"the child of {fill.__name__} ends with the status {code}")
    finally:
        del os.environ[RECORDING_PAUSE_VARIABLE]
    return failures


def main() -> int:
    """Run each check, and return 0 when none has a problem."""
    torch.set_num_threads(1)
    torch.set_num_interop_threads(1)
    judges: dict[str, Callable[[], list[str]]] = {"end": judge_the_end, "threads": judge_threads,
                                                  "left out": judge_left_out}
    has_problem = False
    for name, judge in judges.items():
        for problem in judge():
            has_problem = True
            print(f"  FAIL: {name}: {problem}", flush=True)
    if not has_problem:
        print(f"test_recording_pause: each of the {len(judges)} checks passed", flush=True)
    return int(has_problem)


if __name__ == "__main__":
    sys.exit(main())

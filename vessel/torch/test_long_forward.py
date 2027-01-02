#!/usr/bin/env python3
"""A wrapped forward of many ops leaves the program alive, and its results are right.

A region holds at most about 262,000 ops, and the detector keeps the newest
524,288 ops of the stream.  Each case compares each result with the eager one.

    past the history   a forward with more ops than the detector keeps, after
                       short forwards that replay.  The short forwards replay
                       again after it
    past a region      forwards with more ops than a region holds.  Each one
                       runs eagerly, and replay_refusals counts the reason
    past the tails     forwards with more ops of many scalars than the tail ring
                       holds, and fewer ops than a region holds.  The pipeline
                       copies each tail out of the ring while the forward runs,
                       so the forwards get a region, and later ones replay
    past the log       forwards with more records of tensors than the metadata
                       log holds, and fewer ops than a region holds.  The
                       program pauses for room, so the recording loses no op.
                       But the log cannot hold one whole forward.  Each one
                       runs eagerly, and replay_refusals counts the reason
    no pause           the same forwards in a session that permits no pause.
                       The detect stage lets the first ops of each one go while
                       the log still has room for 8,192 records, so the log
                       refuses an op only when the program is faster than the
                       pipeline for so long.  Each forward runs eagerly, and
                       replay_refusals counts one of the two reasons for it
    the reason         a model whose calls are all too long says so in the log,
                       one time
    two branches       a forward with two branches after one prefix, whose
                       regions have more than 1,024 slots each.  A call of one
                       branch leaves the replay of the other one in the middle
    the memory         the largest resident memory of the cases before it.  The
                       copy of a region that a replay reads holds the tensors
                       that the ops have, and not the most that an op can have
"""

from __future__ import annotations

import logging
import os
import sys
from collections.abc import Callable
from pathlib import Path

import torch
from torch import nn

sys.path.insert(0, str(Path(__file__).resolve().parent))

from crucible_native import (CALLS_TO_REASON, EAGER_REASONS, RECORDING_PAUSE_VARIABLE, CrucibleNative,
                             CrucibleStatus, EagerReasons, ReplayOutcome)

# The ops of a short forward, more ops than a region holds, and more ops than the history of the detector keeps
# (MAX_PERIOD and HISTORY_MAX_CAPACITY of crucible/IterationDetector.h).
SHORT_TURNS = 4
PAST_A_REGION = 400_000
PAST_THE_HISTORY = 700_000
# The convolutions of a forward with more tails than the tail ring, which holds 65,536 (TAIL_CAPACITY of
# crucible/MetaLog.h).  PyTorch 2.16 records about 10 ops for one convolution, and about 5 of them have a tail.  So the
# forward has about 70,000 tails and 140,000 ops, fewer than a region holds.
PAST_THE_TAILS = 14_000
# The tensors of one concatenation, and the concatenations of a forward that fills the metadata log.  The log holds
# 1,048,576 records (DEFAULT_CAPACITY of crucible/MetaLog.h), and one op of the forward has 31.
TENSORS_OF_A_CAT = 30
PAST_THE_LOG = 40_000
# The calls that give a short forward its replay.
WARM_CALLS = 12
# The ops of the common prefix and of the tail of a forward with two branches.  Each op gives one slot.
BRANCH_OPS = 700
# The most resident memory of the test, in KiB.  The cases take about 720 MiB, and about 80 more when the kernel moves
# the thread to another memory node between two copies of the largest region.  That region has 140,000 ops with 2.4
# tensors each.  A copy with a place for 32 tensors at each op takes 730 MiB more, so it passes this limit.
MOST_MEMORY_KIB = 1024 * 1024


class Loop(nn.Module):
    """Some turns of one addition."""

    def __init__(self) -> None:
        """Start with a short loop."""
        super().__init__()
        self.turns = SHORT_TURNS

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Add one to the source in each turn."""
        for _ in range(self.turns):
            source = source + 1.0
        return source


class Convolutions(nn.Module):
    """Some turns of one convolution, whose scalars do not fit the record of one op."""

    def __init__(self, turns: int) -> None:
        """Keep the count of the turns, and a kernel of one."""
        super().__init__()
        self.turns = turns
        self.register_buffer("kernel", torch.ones(1, 1, 1, 1))

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Convolve the source with the kernel in each turn."""
        for _ in range(self.turns):
            source = torch.conv2d(source, self.kernel)
        return source


class Concatenations(nn.Module):
    """Some turns of one concatenation of many tensors, each with a record in the metadata log."""

    def __init__(self, turns: int) -> None:
        """Keep the count of the turns."""
        super().__init__()
        self.turns = turns

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Concatenate the source with itself in each turn, and return the last result."""
        result = source
        for _ in range(self.turns):
            result = torch.cat([source] * TENSORS_OF_A_CAT)
        return result


class Branch(nn.Module):
    """A run of additions, and then one of two tails."""

    def __init__(self) -> None:
        """Start with the first tail."""
        super().__init__()
        self.is_other = False

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Run the prefix and the tail of the call, with each result alive, so each op has a slot of its own."""
        kept = [source]
        for _ in range(BRANCH_OPS):
            kept.append(kept[-1] + 1.0)
        for _ in range(BRANCH_OPS):
            kept.append(torch.tanh(kept[-1]) if self.is_other else torch.sigmoid(kept[-1]))
        return kept[-1]


def replays_of(ctx: CrucibleNative) -> int:
    """Return the count of the calls that a replay answered."""
    return ctx.replay_outcomes[ReplayOutcome.DONE]


def run_loops(ctx: CrucibleNative, model: Loop, turns: int, calls: int) -> list[str]:
    """Call the loop with the number of turns, and return one line for each wrong result."""
    model.turns = turns
    problems = []
    for call in range(calls):
        result = model(torch.full((4,), float(call)))
        ctx.flush()
        if not torch.equal(result, torch.full((4,), float(call + turns))):
            problems.append(f"call {call} of {turns} turns gives {result.tolist()}")
    return problems


def judge_past_the_history() -> list[str]:
    """Run a forward with more ops than the history of the detector between two loops of short forwards."""
    model = Loop().eval()
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        problems = run_loops(ctx, model, SHORT_TURNS, WARM_CALLS)
        before = replays_of(ctx)
        problems += run_loops(ctx, model, PAST_THE_HISTORY, 1)
        problems += run_loops(ctx, model, SHORT_TURNS, WARM_CALLS)
        after = replays_of(ctx)
    if before == 0 or after == before:
        problems.append(f"the short forwards got {before} replays before the long one, and {after - before} after it")
    return problems


def judge_past_a_region() -> list[str]:
    """Run some forwards with more ops than a region holds, each two times or more in a row."""
    calls = 3
    model = Loop().eval()
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        problems = run_loops(ctx, model, PAST_A_REGION, calls)
        counts = dict(ctx.replay_refusals)
        if ctx.is_compiled():
            problems.append("a forward that is too long got a region")
    if counts != {"too long": calls}:
        problems.append(f"replay_refusals counts {counts}")
    return problems


def judge_past_the_tails() -> list[str]:
    """Run some forwards with more tails than the tail ring holds, and look for a replay of the last ones.

    A busy host can delay the pipeline until a ring is full.  The program then pauses for room, so the recording loses
    nothing.  The session replays a call after five calls of the same forward.
    """
    calls = 7
    model = Convolutions(PAST_THE_TAILS).eval()
    problems = []
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        for call in range(calls):
            source = torch.full((1, 1, 1, 1), float(call))
            if not torch.equal(model(source), source):
                problems.append(f"call {call} gives another result than its source")
            ctx.flush()
        status = ctx.status()
        lost = status.metalog_refused_tails + status.ring_drops
        replays = replays_of(ctx)
        counts = dict(ctx.replay_refusals)
    if lost != 0:
        problems.append(f"the recording lost {lost} ops")
    if replays == 0:
        problems.append(f"no call of {PAST_THE_TAILS} convolutions replayed, and replay_refusals counts {counts}")
    return problems


def run_past_the_log(problems: list[str], reasons: set[str]) -> CrucibleStatus:
    """Run some forwards with more records than the metadata log holds, and look for the reason of each one.

    Args:
        problems: The texts of the problems, which the run adds to
        reasons: The names of the reasons of which replay_refusals must count one for each call

    Returns:
        The status of the Vigil after the last forward
    """
    calls = 3
    model = Concatenations(PAST_THE_LOG).eval()
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        for call in range(calls):
            source = torch.full((1,), float(call))
            if not torch.equal(model(source), torch.full((TENSORS_OF_A_CAT,), float(call))):
                problems.append(f"call {call} gives another result than its source")
            ctx.flush()
        counts = dict(ctx.replay_refusals)
        if ctx.is_compiled() or ctx.diverged_count() != 0:
            problems.append("a forward that is past the log got a region")
        status = ctx.status()
    if sum(counts.values()) != calls or not counts.keys() <= reasons:
        problems.append(f"replay_refusals counts {counts}")
    return status


def judge_past_the_log() -> list[str]:
    """Run some forwards that the log cannot hold, in a session that pauses for room, so it loses no op."""
    problems: list[str] = []
    status = run_past_the_log(problems, {"past the log"})
    lost = status.metalog_refused_ops + status.metalog_refused_tails + status.ring_drops
    if lost != 0:
        problems.append(f"the recording lost {lost} ops")
    if status.iterations_past_log == 0:
        problems.append("the status counts no iteration past the log")
    return problems


def judge_no_pause() -> list[str]:
    """Run the same forwards in a session that permits no pause, so the program never waits for room."""
    problems: list[str] = []
    os.environ[RECORDING_PAUSE_VARIABLE] = "0"
    try:
        status = run_past_the_log(problems, {"past the log", "refused ops"})
    finally:
        del os.environ[RECORDING_PAUSE_VARIABLE]
    if status.metalog_refused_ops == 0 and status.iterations_past_log == 0:
        problems.append("the status counts no iteration past the log and no refused op")
    if status.recording_pauses != 0:
        problems.append(f"the recording paused {status.recording_pauses} times")
    return problems


def judge_the_reason() -> list[str]:
    """Note the reason for as many calls as the log waits for, and read the log."""
    lines: list[str] = []

    class Keep(logging.Handler):
        """Keep the text of each record."""

        def emit(self, record: logging.LogRecord) -> None:
            """Add the text to the lines."""
            lines.append(record.getMessage())

    handler = Keep()
    logger = logging.getLogger("crucible_native")
    logger.addHandler(handler)
    try:
        reasons = EagerReasons("Loop", {})
        for _ in range(2 * CALLS_TO_REASON):
            reasons.note("too long", is_verify=False)
    finally:
        logger.removeHandler(handler)
    said = sum(EAGER_REASONS["too long"].text in line for line in lines)
    return [] if said == 1 else [f"the log names the reason {said} times"]


def judge_two_branches() -> list[str]:
    """Give each branch a region, and then let the branches take turns."""
    model, twin = Branch().eval(), Branch().eval()
    problems = []
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        turns = [False] * WARM_CALLS + [True] * WARM_CALLS + [call % 2 == 0 for call in range(WARM_CALLS)]
        for call, is_other in enumerate(turns):
            source = torch.full((4,), call / len(turns))
            model.is_other = twin.is_other = is_other
            result = model(source)
            ctx.flush()
            with ctx.unrecorded():
                if not torch.equal(result, twin(source)):
                    problems.append(f"call {call} of the branch {is_other} gives another result than the eager one")
        if ctx.diverged_count() == 0:
            problems.append("no call left the region of the other branch")
    return problems


def judge_the_memory() -> list[str]:
    """Compare the largest resident memory of the process with its limit.

    The count of the process starts at its exec, and ru_maxrss of getrusage can hold the memory of the parent.
    """
    lines = Path("/proc/self/status").read_text(encoding="utf-8").splitlines()
    peak = next(int(line.split()[1]) for line in lines if line.startswith("VmHWM:"))
    return [f"the cases took {peak} KiB of memory, more than {MOST_MEMORY_KIB}"] if peak > MOST_MEMORY_KIB else []


def main() -> int:
    """Run each case, and return 0 when no case has a problem."""
    torch.set_num_threads(1)
    judges: dict[str, Callable[[], list[str]]] = {
        "past the history": judge_past_the_history,
        "past a region": judge_past_a_region,
        "past the tails": judge_past_the_tails,
        "past the log": judge_past_the_log,
        "no pause": judge_no_pause,
        "the reason": judge_the_reason,
        "two branches": judge_two_branches,
        "the memory": judge_the_memory,
    }
    has_problem = False
    for name, judge in judges.items():
        for problem in judge():
            has_problem = True
            print(f"  FAIL: {name}: {problem}", flush=True)
    if not has_problem:
        print(f"test_long_forward: each of the {len(judges)} cases passed", flush=True)
    return int(has_problem)


if __name__ == "__main__":
    sys.exit(main())

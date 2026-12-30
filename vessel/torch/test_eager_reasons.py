#!/usr/bin/env python3
"""A model whose calls get no replay says why in the log, one time for each reason.

A call with no replay runs the eager forward, so its result is right and only
the log can show that the replay gives no gain (EagerReasons of
crucible_native.py).  Each case runs a loop that some program could hold.

    said       the log holds the warning of the reason of the case, one time,
               and replay_refusals counts its calls
    silent     a loop whose calls replay writes no such warning, and neither
               does a loop that writes the state of its model from time to time,
               nor one that runs other ops between two calls, with a record of
               them or with none
    pace       the verifies of a model that gets no plan become rarer, also when
               its sizes take turns after each two calls, and one size alone
               replays again after them (VerifyPace), and a model whose cause goes
               away replays again
"""

from __future__ import annotations

import contextlib
import functools
import logging
import sys
from collections.abc import Callable
from pathlib import Path
from typing import Any, NamedTuple

import torch
from torch import nn
from torch.nn import functional

sys.path.insert(0, str(Path(__file__).resolve().parent))

from crucible_native import (CALLS_BETWEEN_VERIFIES, CALLS_TO_REASON, EAGER_REASONS, REGIONS_WITH_A_PACE,
                             CrucibleNative, ReplayOutcome, VerifyPace)
from replay_pins import ForwardTrace

WIDTH = 8
SEED = 11
# The calls of a case: some iterations that give the first region, and enough
# calls in a row after them for a reason that can pass.  With two sizes in rows of
# two calls not each call finds a region.  The region of a forward can come one
# forward later (note_exit of BackgroundThread.h).
CALLS = 8 * CALLS_TO_REASON
INPUTS = [torch.randn(4, WIDTH, generator=torch.Generator().manual_seed(SEED + call)) for call in range(CALLS)]
SIZED = [torch.ones(1 + call % 2, WIDTH) for call in range(CALLS)]
ROWS_OF_TWO = [torch.ones(1 + call // 2 % 2, WIDTH) for call in range(CALLS)]

# The call with this index on a model, in a session.
Body = Callable[[CrucibleNative, nn.Module, int], Any]


class Net(nn.Module):
    """Two linear layers, with a buffer that a caller can pass as an argument."""

    def __init__(self) -> None:
        """Make the layers and the buffer."""
        super().__init__()
        self.first = nn.Linear(WIDTH, WIDTH)
        self.last = nn.Linear(WIDTH, WIDTH)
        self.register_buffer("known", torch.ones(4, WIDTH))
        self.turn = 0

    def forward(self, source: torch.Tensor, scale: float = 1.0, notes: list[float] | None = None) -> torch.Tensor:
        """Run the two layers with a relu between them."""
        return self.last(functional.relu(self.first(source))) * scale


class MarkedTensor(torch.Tensor):
    """A subclass of torch.Tensor with no code of its own."""


def call_plain(_ctx: CrucibleNative, model: nn.Module, call: int) -> torch.Tensor:
    """Call the model on one tensor."""
    return model(INPUTS[call])


def call_with_grad(_ctx: CrucibleNative, model: nn.Module, call: int) -> torch.Tensor:
    """Call the model with grad mode on."""
    with torch.enable_grad():
        return model(INPUTS[call])


def call_under(make_mode: Callable[[], contextlib.AbstractContextManager[Any]]) -> Body:
    """Return a call of the model under a mode."""

    def run(_ctx: CrucibleNative, model: nn.Module, call: int) -> torch.Tensor:
        """Call the model under the mode."""
        with make_mode():
            return model(INPUTS[call])

    return run


def call_with_argmax(_ctx: CrucibleNative, model: nn.Module, call: int) -> torch.Tensor:
    """Call the model, and take the argmax of its result in the session."""
    return model(INPUTS[call]).argmax(-1)


def call_with_unrecorded_argmax(ctx: CrucibleNative, model: nn.Module, call: int) -> torch.Tensor:
    """Call the model, and take the argmax of its result with no record."""
    result = model(INPUTS[call])
    with ctx.unrecorded():
        return result.argmax(-1)


def call_after_write(every: int) -> Body:
    """Return a call of the model that writes an attribute of it before each call whose index every divides."""

    def run(_ctx: CrucibleNative, model: nn.Module, call: int) -> torch.Tensor:
        """Write the attribute when the turn comes, and call the model."""
        if call % every == 0:
            model.turn = call
        return model(INPUTS[call])

    return run


def add_hook(model: nn.Module) -> None:
    """Give the first layer a hook that changes nothing."""
    model.first.register_forward_hook(lambda *_: None)


def give_subclass(model: nn.Module) -> None:
    """Make the buffer an object of a subclass of torch.Tensor."""
    model.known = model.known.as_subclass(MarkedTensor)


class Case(NamedTuple):
    """One loop: the reason that the log must name, or None, the call of the loop, and a change of the model."""

    reason: str | None
    body: Body
    change: Callable[[nn.Module], None] = lambda _: None


CASES: dict[str, Case] = {
    "plain call": Case(None, call_plain),
    "keyword argument": Case(None, lambda _ctx, model, call: model(source=INPUTS[call])),
    "grad mode": Case("grad mode", call_with_grad),
    "autocast": Case("autocast", call_under(lambda: torch.autocast("cpu", torch.bfloat16))),
    "default device": Case("function mode", call_under(lambda: torch.device("cpu"))),
    "number as an argument": Case(None, lambda _ctx, model, call: model(INPUTS[call], 2.0)),
    "list as an argument": Case("argument", lambda _ctx, model, call: model(INPUTS[call], notes=[2.0])),
    "another number at each call": Case("argument", lambda _ctx, model, call: model(INPUTS[call], float(call))),
    "subclass as an argument": Case(
        "tensor class", lambda _ctx, model, call: model(INPUTS[call].as_subclass(MarkedTensor))),
    "subclass as a buffer": Case("subclass", call_plain, give_subclass),
    "buffer as an argument": Case("known argument", lambda _ctx, model, _call: model(model.known)),
    "hook of a layer": Case("hooks", call_plain, add_hook),
    "argmax after the call": Case(None, call_with_argmax),
    "random input": Case(None, lambda _ctx, model, _call: model(torch.randn(4, WIDTH))),
    "argmax with no record": Case(None, call_with_unrecorded_argmax),
    "two sizes in rows of two": Case("other ops", lambda _ctx, model, call: model(ROWS_OF_TWO[call])),
    "two sizes in turns": Case("alone", lambda _ctx, model, call: model(SIZED[call])),
    "write before each call": Case("STALE", call_after_write(1)),
    "write from time to time": Case(None, call_after_write(CALLS // 4)),
}


class Lines(logging.Handler):
    """A handler that keeps the text of each record."""

    def __init__(self) -> None:
        """Start with no line."""
        super().__init__()
        self.lines: list[str] = []

    def emit(self, record: logging.LogRecord) -> None:
        """Keep the text of the record."""
        self.lines.append(record.getMessage())


def judge_case(case: Case) -> list[str]:
    """Run the loop of a case in a session, and return one line for each problem.  Linear in the calls."""
    torch.manual_seed(SEED)
    model = Net().eval()
    case.change(model)
    handler = Lines()
    logger = logging.getLogger("crucible_native")
    logger.addHandler(handler)
    try:
        with CrucibleNative() as ctx, torch.no_grad():
            ctx.enable_region_replay(model)
            for call in range(CALLS):
                case.body(ctx, model, call)
                ctx.flush()
            counts = dict(ctx.replay_refusals)
            replays = ctx.replay_outcomes[ReplayOutcome.DONE]
    finally:
        logger.removeHandler(handler)
    said = {name: sum(reason.text in line for line in handler.lines) for name, reason in EAGER_REASONS.items()}
    problems = [f"the log names the reason {name} {count} times" for name, count in said.items() if count > 1]
    if case.reason is None:
        problems += [f"the log names the reason {name}" for name, count in said.items() if count]
        if replays == 0:
            problems.append("no call replays")
        return problems
    if said[case.reason] != 1:
        problems.append(f"the log names the reason {case.reason} {said[case.reason]} times, not one time")
    if counts.get(case.reason, 0) < EAGER_REASONS[case.reason].after:
        problems.append(f"replay_refusals counts {counts}")
    return problems


def judge_pace() -> list[str]:
    """Count the verifies of many calls with no plan, and return one line for each problem of the pace."""
    pace = VerifyPace()
    first, second = 1, 2
    verified = [call for call in range(4 * CALLS_BETWEEN_VERIFIES) if pace.should_verify(first)]
    gaps = [later - earlier for earlier, later in zip(verified, verified[1:])]
    doubled = [2 ** power for power in range(1, 30) if 2 ** power < CALLS_BETWEEN_VERIFIES]
    problems = []
    if gaps[:CALLS_TO_REASON] != [1] * CALLS_TO_REASON:
        problems.append(f"the first gaps between two verifies are {gaps[:CALLS_TO_REASON]}")
    if gaps[CALLS_TO_REASON:CALLS_TO_REASON + len(doubled)] != doubled or max(gaps) != CALLS_BETWEEN_VERIFIES:
        problems.append(f"the later gaps between two verifies are {gaps[CALLS_TO_REASON:]}")
    if not pace.should_verify(second) or not pace.should_verify(second):
        problems.append("a new region starts no count of its own")
    pace.should_verify(first)
    if [pace.should_verify(first) for _ in range(CALLS_TO_REASON)] == [True] * CALLS_TO_REASON:
        problems.append("a region that comes back starts its count again")
    pace.note_answered(second)
    if [pace.should_verify(first) for _ in range(CALLS_TO_REASON)] == [True] * CALLS_TO_REASON:
        problems.append("a plan of one region starts the count of another one again")
    pace.note_answered(first)
    if [pace.should_verify(first) for _ in range(CALLS_TO_REASON)] != [True] * CALLS_TO_REASON:
        problems.append("a plan that answered calls does not start the count of its region again")
    return problems


def judge_turns() -> list[str]:
    """Count the verifies for regions that take turns, up to more regions than the counts."""
    problems = []
    for regions, calls in ((1, 4000), (2, 4000), (5, 4000), (REGIONS_WITH_A_PACE + 40, 40_000)):
        pace = VerifyPace()
        verifies = sum(pace.should_verify(1 + call % regions) for call in range(calls))
        most = min(regions, REGIONS_WITH_A_PACE + 1) * (CALLS_TO_REASON + 10) + calls // CALLS_BETWEEN_VERIFIES
        if not regions * CALLS_TO_REASON // 8 < verifies <= most:
            problems.append(f"{regions} regions in turn give {verifies} verifies in {calls} calls, and the most is {most}")
    return problems


def judge_sizes_in_turn() -> list[str]:
    """Count the traces of a model whose sizes take turns after each two calls, and then wait for the replay of one
    size.  Two sizes that take turns after each call give one of them a plan (InputHistory)."""
    torch.manual_seed(SEED)
    model, traces, wrong = Net().eval(), [0], 0
    plain = ForwardTrace.__enter__

    def enter(trace: ForwardTrace) -> ForwardTrace:
        """Count the trace, and start it."""
        traces[0] += 1
        return plain(trace)

    ForwardTrace.__enter__ = enter
    try:
        with CrucibleNative() as ctx, torch.no_grad():
            ctx.enable_region_replay(model)
            for call in range(1000):
                source = torch.rand(4 + call // 2 % 2, WIDTH)
                result = model(source)
                with ctx.unrecorded():
                    wrong += int(not torch.equal(result, Net.forward(model, source)))
                if call < 40:
                    ctx.flush()
            in_turn = traces[0]
            first = next((call for call in range(1100) if run_one(ctx, model) > 0), None)
    finally:
        ForwardTrace.__enter__ = plain
    problems = [] if wrong == 0 else [f"{wrong} calls give a wrong result"]
    if not 20 < in_turn <= 2 * (CALLS_TO_REASON + 10) + 1:
        problems.append(f"{in_turn} of 1000 calls run under a trace")
    return problems if first is not None else [*problems, "no call of one size replays after the turns"]


def run_one(ctx: CrucibleNative, model: Net) -> int:
    """Call a model on one size, and give the count of the replays."""
    model(torch.rand(4, WIDTH))
    ctx.flush()
    return ctx.replay_outcomes[ReplayOutcome.DONE]


def judge_return() -> list[str]:
    """Give a model no plan for some calls, take the cause away, and wait for a replay for as many calls."""
    torch.manual_seed(SEED)
    model = Net().eval()
    hook = model.first.register_forward_hook(lambda *_: None)
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        for call in range(CALLS):
            call_plain(ctx, model, call)
            ctx.flush()
        verifies = ctx.replay_refusals.get("hooks", 0)
        hook.remove()
        for call in range(CALLS):
            call_plain(ctx, model, call)
        replays = ctx.replay_outcomes[ReplayOutcome.DONE]
    problems = [] if replays else [f"no call of {CALLS} replays after the hook is gone"]
    if verifies > CALLS // 2:
        problems.append(f"{verifies} of {CALLS} calls ran a verify under the hook")
    return problems


def main() -> int:
    """Run each case, and return 0 when no case has a problem."""
    torch.set_num_threads(1)
    has_problem = False
    judges = {name: functools.partial(judge_case, case) for name, case in CASES.items()}
    judges |= {"pace of the verifies": judge_pace, "regions in turn": judge_turns, "sizes in turn": judge_sizes_in_turn,
               "cause that goes away": judge_return}
    for name, judge in judges.items():
        for problem in judge():
            has_problem = True
            print(f"  FAIL: {name}: {problem}", flush=True)
    if not has_problem:
        print(f"test_eager_reasons: each of the {len(judges)} cases passed", flush=True)
    return int(has_problem)


if __name__ == "__main__":
    sys.exit(main())

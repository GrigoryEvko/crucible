#!/usr/bin/env python3
"""A refusal of a replay stops the calls that its reason says something about (RefusalReach, InputHistory).

A forward can run other ops for a rare input, such as a mask for one row.  A
replay can refuse these ops, and the usual input must keep its replay.  A rare
input can also come alone each time, and then its calls must not take the region
from the usual one.

    one reason each   a rare input whose forward runs an op of a dynamic shape,
                      draws random numbers, gives a tuple or a view of the
                      weight, reads a value on the host, calls random.random,
                      reads a constant that changes at each call, or asks a
                      tensor for a fact.  It comes as the first call, in the
                      middle, or as each tenth call.  The usual calls replay, and
                      each result is the eager one
    divergent         three follows in a row that diverge end the model, also when
                      only a rare input diverges.  They show a state that the
                      pins missed, and two later follows can agree by chance
    orders            two inputs in turn, many lengths that each come one time, and
                      good inputs in runs after them.  In each order, as many calls
                      replay as when each call is recorded, or more, apart from one
                      or two that a wrong guess costs
    region            a call whose input is not the one of the region that stands runs
                      with no verify, and an input that runs the region anyway
                      verifies from its next call on (RegionInputs)
    first trace       the first call of an input verifies under any region, so a
                      forward that writes a state for a short input refuses that input
                      alone, also when its rows end before it has a region
    guess             the same for the rule alone (InputHistory), over random
                      orders of inputs and with a model of the cost of a new
                      row.  A wrong guess costs one call, so an order can lose
                      some replays
    one input         a flag of the module picks the rare path, so the usual and
                      the rare calls have one input.  A few usual calls run
                      eagerly after each rare one, and the others replay
    refused usual     a model with one input that a replay refuses tries again
                      after 2, 4, 8 and so on of its calls.  The session records
                      no other call, so 16384 later calls hold one record
    change of input   a good input after a long run of a refused one, alone or as
                      each n-th call, replays after the calls that a new model
                      needs
    good again        a refused input whose reason goes away replays after some of
                      its calls, while the plan of the usual input stays
    third input       a good input that comes after a long run of a refused one and
                      after the plan of the usual one replays at once
    follows           a refused call between two usual ones keeps the plan and
                      takes no place in the schedule of the sampled follows
    each refused      a model whose eight inputs are all refused, with no answer
                      of a plan, runs eagerly for the rest of the session
    many rare         40 rare inputs of a model that replays, which is more than
                      have a record, still give few verifies
    nested            a nested tensor, which has no plain shape, raises no error
    word              the word of a call differs for another kind of tensor, other
                      sizes, another element type and another count of arguments
    text              the log names the op, the line and the sizes of the call,
                      and says that calls with other sizes can still replay.  It
                      does not say so for a reason in the code of the forward.  It
                      names an input one time, and at most eight inputs of a model

Usage:
    python test_input_refusals.py [CASE ...]

Exit 0 when each case passes, 1 otherwise.
"""

from __future__ import annotations

import logging
import math
import random
import sys
from collections.abc import Callable
from pathlib import Path
from typing import Any, TypeVar

import torch
from torch import nn

sys.path.insert(0, str(Path(__file__).resolve().parent))

import crucible_native
from case_runner import run_cases
from crucible_native import (CALLS_BETWEEN_TRIES, FOLLOW_DIVERGENCES_TO_EAGER, INPUTS_WITH_A_RECORD, INPUTS_WITH_A_TRACE,
                             MOST_REFUSED_INPUTS, REGIONS_WITH_A_PACE, TRY_CALLS, CrucibleNative, InputHistory,
                             RegionInputs, ReplayFollow, ReplayOutcome, VerifyPace)

WIDTH = 8
# The rows of a short batch of ShortNet.
SHORT_ROWS = 3
CALLS = 240
# The calls up to a sure replay of a new model.
WARM_CALLS = 24
# The usual calls that run eagerly from the end of a plan up to the first answer of the next one.  Two are for the
# region, one for the verify, two for the first follows, one for a sampled follow, and two for a slow background thread.
RESTART_CALLS = 8
# The calls of a refused input in a row after which its tries come thousands of calls apart.
LONG_RUN = 8192
USUAL, RARE = torch.randn(4, WIDTH), torch.randn(1, WIDTH)
Body = Callable[[nn.Linear, torch.Tensor], Any]


class BranchNet(nn.Module):
    """A net that runs another body for an argument with one row, or while its flag is on."""

    def __init__(self, other: Body) -> None:
        """Keep the other body, and make the layer from a fixed seed."""
        super().__init__()
        torch.manual_seed(11)
        self.lin = nn.Linear(WIDTH, WIDTH)
        self.other = other
        self.is_rare = False

    def forward(self, source: torch.Tensor) -> Any:
        """Run the body of the argument."""
        if source.size(0) == 1 or self.is_rare:
            return self.other(self.lin, source)
        return torch.relu(self.lin(source)) * 2.0


class Limits:
    """A holder of a constant that no pin of a replay watches, because the program puts it into the module math."""

    calls = 0

    @classmethod
    def change_pi(cls) -> None:
        """Give math.pi another value."""
        cls.calls += 1
        math.pi = 3.0 + cls.calls / 1000.0


# The rare bodies, and whether two eager calls give one result.
BODIES: dict[str, tuple[Body, bool]] = {
    "dynamic shape": (lambda lin, source: lin(source)[lin(source) > 0.0].sum(), True),
    "dropout": (lambda lin, source: torch.dropout(lin(source), 0.5, True), False),
    "tuple": (lambda lin, source: (lin(source), source * 2.0), True),
    "view of the weight": (lambda lin, source: (lin(source), lin.weight[:2])[1], True),
    "host read": (lambda lin, source: lin(source) * float(source.sum()), True),
    "module random": (lambda lin, source: lin(source) * random.random(), False),
    "constant that changes": (lambda lin, source: lin(source) * math.pi, True),
    "fact of a tensor": (lambda lin, source: lin(source) * (1.0 + source._version), True),
}
# The calls with the rare input among CALLS calls, and the plans of the usual input that a rare call can end.  A run of
# rare calls ends one plan.  Rare calls that come alone end the plan at the first three of them, and at the tries
# after 2, 4, 8 and 16 of them.
PLACES: dict[str, tuple[Callable[[int], bool], int]] = {
    "first call": (lambda call: call == 0, 0),
    "middle": (lambda call: call == CALLS // 2, 1),
    "run of six": (lambda call: CALLS // 2 <= call < CALLS // 2 + 6, 1),
    "each tenth call": (lambda call: call % 10 == 9, 7),
}


def is_same(left: Any, right: Any) -> bool:
    """True when two results of a body have the same bits."""
    if isinstance(left, tuple):
        return all(map(torch.equal, left, right))
    return torch.equal(left, right)


def judge_rare(body: str, place: str) -> list[str]:
    """Call a net with a usual input, and with a rare one at some places, and count the calls that replay.

    A usual input whose plan ended runs RESTART_CALLS calls eagerly up to the
    first answer of its next plan.
    """
    other, has_one_result = BODIES[body]
    is_rare, restarts = PLACES[place]
    model, twin = BranchNet(other), BranchNet(other)
    problems = []
    keep = math.pi
    replays = 0
    try:
        with CrucibleNative() as ctx, torch.no_grad():
            ctx.enable_region_replay(model)
            for call in range(CALLS):
                source = RARE if is_rare(call) else USUAL
                if is_rare(call):
                    Limits.change_pi()
                before = ctx.replay_outcomes[ReplayOutcome.DONE]
                result = model(source)
                if not is_rare(call):
                    replays += ctx.replay_outcomes[ReplayOutcome.DONE] - before
                with ctx.unrecorded():
                    if (has_one_result or not is_rare(call)) and not is_same(result, twin(source)):
                        problems.append(f"call {call} gives another result than the eager forward")
                ctx.flush()
    finally:
        math.pi = keep
    usual = sum(not is_rare(call) for call in range(CALLS))
    if replays < usual - RESTART_CALLS * (1 + restarts):
        problems.append(f"{replays} of {usual} usual calls replay")
    return problems


def count_replays(model: BranchNet, ctx: CrucibleNative, calls: int, is_rare: Callable[[int], bool]) -> int:
    """Call the model with one input, with the flag on at the rare calls, and count the replays."""
    before = ctx.replay_outcomes[ReplayOutcome.DONE]
    for call in range(calls):
        # Each write of the flag ends the plan, also one that gives it the same value.
        if model.is_rare != is_rare(call):
            model.is_rare = is_rare(call)
        model(USUAL)
        ctx.flush()
    if model.is_rare:
        model.is_rare = False
    return ctx.replay_outcomes[ReplayOutcome.DONE] - before


def judge_one_input() -> list[str]:
    """Let a flag pick the rare path, and count the usual calls that replay after one rare call and between many."""
    problems = []
    for body in ("dynamic shape", "dropout"):
        model = BranchNet(BODIES[body][0])
        with CrucibleNative() as ctx, torch.no_grad():
            ctx.enable_region_replay(model)
            count_replays(model, ctx, WARM_CALLS, lambda _call: False)
            count_replays(model, ctx, 1, lambda _call: True)
            after_one = count_replays(model, ctx, 100, lambda _call: False)
            between = count_replays(model, ctx, 100, lambda call: call % 10 == 0)
            print(f"  one input, {body}: {after_one} of 100 calls replay after one rare call, and {between} of 90 "
                  f"with a rare call in each ten", flush=True)
            if after_one < 90:
                problems.append(f"{after_one} of 100 calls replay after one rare call with {body}")
            if between < 30:
                problems.append(f"{between} of 90 calls replay with a rare call in each ten with {body}")
    return problems


# An object that takes attributes and has no __dict__, so no watch can see a write of one.
COIN = TypeVar("COIN")


def hide_coin(lin: nn.Linear, source: torch.Tensor) -> torch.Tensor:
    """Run the layer times one of two numbers, by an attribute that no watch sees."""
    return lin(source) * COIN.face


def judge_divergent() -> list[str]:
    """Call a net that hides a random number, always or for a rare input only, and look for replays after the end."""
    problems = []
    for name, first, hiding in (("the usual input", RARE, RARE), ("a rare input", USUAL, RARE)):
        model = BranchNet(hide_coin)
        random.seed(3)
        with CrucibleNative() as ctx, torch.no_grad():
            ctx.enable_region_replay(model)
            for source, calls in ((first, WARM_CALLS), (hiding, 4 * CALLS), (first, CALLS)):
                before = ctx.replay_outcomes[ReplayOutcome.DONE]
                for _ in range(calls):
                    COIN.face = random.choice((2.0, 3.0))
                    model(source)
                    ctx.flush()
            replays = ctx.replay_outcomes[ReplayOutcome.DONE] - before
            divergences = ctx.follow_counts["follow_divergences"]
            refusal = str(ctx.replay_refusal)
        if divergences < FOLLOW_DIVERGENCES_TO_EAGER or "follows in a row" not in refusal or replays != 0:
            problems.append(f"{name} hides a number: {divergences} follows diverge, {replays} calls replay after them, "
                            f"and the refusal is {refusal!r}")
    return problems


def runs_of(length: int, calls: int, *rows: int) -> list[int]:
    """The rows of calls whose inputs come in runs of a length, one after the other."""
    return [rows[call // length % len(rows)] for call in range(calls)]


def make_rows_of_two_inputs() -> list[int]:
    """The rows of 1500 calls: two inputs in rows of random lengths, and an odd length in some calls.

    The first call of each row comes while the region of the other input stands.
    When such calls count as verifies of that region, its own calls wait for a
    verify more and more (VerifyPace), and a third fewer calls replay.
    """
    draw = random.Random(49)
    count, stay = draw.choice((2, 3, 5, 9, 17, 25)), draw.choice((0.3, 0.6, 0.8, 0.9, 0.97))
    weights = [draw.random() ** draw.choice((1, 4)) for _ in range(count)]
    current, order = 0, []
    while len(order) < 1500:
        if draw.random() > stay:
            current = draw.choices(range(count), weights)[0]
        order.append(4 + current if draw.random() > 0.02 else 1000 + len(order))
    return order


class ShortNet(nn.Module):
    """A layer that counts its short batches, as a program does for a log."""

    short = 0

    def __init__(self) -> None:
        """Make the layer."""
        super().__init__()
        self.lin = nn.Linear(WIDTH, WIDTH)

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Count a short batch, and run the layer."""
        if source.shape[0] == SHORT_ROWS:
            self.short += 1
        return self.lin(source)


class KeptPace(VerifyPace):
    """A pace that keeps each region that a session asks it for."""

    asked: list[int] = []

    def should_verify(self, region: int) -> bool:
        """Keep the region, and give the answer of the pace."""
        self.asked.append(region)
        return super().should_verify(region)


def judge_first_trace() -> list[str]:
    """Call a net with rows of five usual inputs and two short ones, and look at the replays, at the refusal and at the
    paces of the first short call."""
    model, calls, paces = ShortNet(), 350, []
    crucible_native.VerifyPace, KeptPace.asked = KeptPace, []
    try:
        with CrucibleNative() as ctx, torch.no_grad():
            ctx.enable_region_replay(model)
            for call in range(calls):
                before = len(KeptPace.asked)
                model(torch.rand(5 if call % 7 < 5 else SHORT_ROWS, WIDTH))
                ctx.flush()
                paces.append(KeptPace.asked[before:])
            replays, refusal = ctx.replay_outcomes[ReplayOutcome.DONE], str(ctx.replay_refusal)
    finally:
        crucible_native.VerifyPace = VerifyPace
    problems = [] if replays > calls // 5 else [f"{replays} of {calls} calls replay"]
    if paces[5] != [0] or not any(any(asked) for asked in paces[:5]):
        problems.append(f"the first short call asks the paces of the regions {paces[5]}")
    if "short" not in refusal:
        problems.append(f"no trace saw the write, and the refusal is {refusal}")
    # Each input gets one trace, and many new inputs get them at a pace.
    inputs = RegionInputs()
    traced = [inputs.should_trace(call_input) for call_input in range(2000)]
    inputs.note_trace(7)
    if not traced[0] or sum(traced) > 40 or inputs.should_trace(7):
        problems.append(f"{sum(traced)} of 2000 new inputs get a trace, and the known one {inputs.should_trace(7)}")
    for call_input in range(10, 10 + INPUTS_WITH_A_TRACE):
        inputs.note_trace(call_input)
    if len(inputs._traced) != INPUTS_WITH_A_TRACE or 7 in inputs._traced:
        problems.append(f"{len(inputs._traced)} inputs are remembered as traced")
    return problems


def judge_region() -> list[str]:
    """Ask for the inputs of two regions, and of a region that nobody ran."""
    inputs = RegionInputs()
    # A region with no input so far takes a call of a row alone.
    answers = [inputs.can_run(1, 7, True), inputs.can_run(1, 7, False)]
    inputs.note_iteration(1, 7)
    answers += [inputs.can_run(1, 7, False), inputs.can_run(1, 8, True), inputs.can_run(2, 8, True)]
    inputs.note_iteration(1, 8)
    answers.append(inputs.can_run(1, 8, False))
    for region in range(10, 10 + REGIONS_WITH_A_PACE):
        inputs.note_iteration(region, 7)
    answers += [inputs.is_known(10), inputs.is_known(1), inputs.can_run(1, 9, True)]
    # An input that no record holds must not run without a verify for ever.
    for call_input in range(INPUTS_WITH_A_RECORD):
        inputs.note_iteration(50, call_input)
    answers.append(inputs.can_run(50, 99, False))
    if answers != [True, False, True, False, True, True, True, False, True, True]:
        return [f"the answers are {answers}"]
    return []


def judge_orders() -> list[str]:
    """Call a net with inputs in some orders, and compare the replays with the ones of a session that records each call.

    The least counts are the ones of such a session, less one or two calls for a
    wrong guess.  They are higher for the three orders in which the guess gains: two
    inputs in turn, many lengths, and a third input beside one that comes alone.
    The one of the rows of random lengths needs RegionInputs.
    """
    problems = []
    draw = random.Random(7)
    warm = [4] * WARM_CALLS
    lengths = [4 if draw.random() < 0.8 else draw.randrange(20, 5000) for _ in range(500)]
    three = ([4] * 20 + [6] + [4] * 20 + [8] * 20) * 40
    odd = [5000 + call if call % 100 == 50 else rows for call, rows in enumerate(runs_of(20, 2400, *range(100, 112)))]
    # For each order: the calls before, the calls that count, and the least replays of them.
    orders = {
        "two inputs in turn": (warm, runs_of(1, 1000, 4, 6), 450),
        "the second of two inputs in turn": (warm + runs_of(1, 1000, 4, 6), [6] * 40, 40 - RESTART_CALLS),
        "many lengths": (warm, lengths, 300),
        "a new input after many lengths": (warm + lengths, [9] * 40, 40 - RESTART_CALLS),
        "four inputs in runs after many lengths": (warm + lengths, runs_of(20, 2400, *range(100, 104)), 1900),
        "sixteen inputs in runs after many lengths": (warm + lengths, runs_of(20, 2400, *range(100, 116)), 1670),
        "one odd length in a hundred calls": (warm, odd, 1530),
        "two inputs in rows of random lengths": (warm, make_rows_of_two_inputs(), 850),
        "a third input in runs beside one that comes alone": (warm + three[:200], three, 2070),
    }
    for name, (before, after, least) in orders.items():
        model = nn.Sequential(nn.Linear(WIDTH, WIDTH), nn.ReLU())
        with CrucibleNative() as ctx, torch.no_grad():
            ctx.enable_region_replay(model)
            for call, rows in enumerate(before + after):
                if call == len(before):
                    start = ctx.replay_outcomes[ReplayOutcome.DONE]
                model(torch.zeros(rows, WIDTH))
                ctx.flush()
            replays = ctx.replay_outcomes[ReplayOutcome.DONE] - start
        print(f"  {name}: {replays} of {len(after)} calls replay", flush=True)
        if replays < least:
            problems.append(f"{name}: {replays} of {len(after)} calls replay, and at least {least} must")
    return problems


# The calls of a row that run eagerly before the first replay, in the model of the cost.
EAGER_CALLS = 5


def count_with_records(order: list[int]) -> int:
    """The replays of an order of inputs when the session records each call.  Linear in the calls."""
    replays = length = 0
    last = -1
    for call_input in order:
        length = length + 1 if call_input == last else 1
        last = call_input
        replays += length > EAGER_CALLS
    return replays


def count_with_guess(order: list[int]) -> int:
    """The replays of the same order when an InputHistory leaves calls out.  Linear in the calls."""
    history = InputHistory()
    replays = length = calls = 0
    row = -1
    for call_input in order:
        if call_input == row and length >= EAGER_CALLS:
            length, calls, replays = length + 1, calls + 1, replays + 1
        elif not history.should_run_alone(call_input, calls):
            length = length + 1 if call_input == row else 1
            row, calls = call_input, 0
            if length == EAGER_CALLS:
                history.note_good_follow(call_input)
    return replays


def make_order(draw: random.Random) -> list[int]:
    """A random order: a usual input with others between, new lengths, two inputs in turn, or runs of all lengths."""
    others = range(1, draw.choice((2, 3, 5, 9, 17, 30)))
    kind, order = draw.randrange(5), []
    for step in range(draw.choice((60, 300))):
        other = draw.choice(others)
        order += (
            [draw.choice((0, *others))] * draw.choice((1, 1, 1, 2, 3, 8, 20)),
            [0] * draw.randrange(1, 12) + [other] * draw.choice((1, 1, 1, 1, 7)),
            [0] * draw.randrange(1, 6) + [1000 + step] * draw.choice((1, 1, 1, 1, 1, 12)),
            [0, 1] * draw.randrange(1, 9) + [draw.randrange(2)] * draw.randrange(1, 14),
            [other] * draw.randrange(1, 30),
        )[kind]
    return order


def judge_guess() -> list[str]:
    """Compare the two counts over random orders of inputs."""
    draw = random.Random(1)
    gains = [count_with_guess(order) - count_with_records(order) for order in (make_order(draw) for _ in range(600))]
    print(f"  random orders: {sum(gains)} replays more, {sum(gain < 0 for gain in gains)} of {len(gains)} orders have "
          f"fewer, and the worst one has {-min(gains)} fewer", flush=True)
    is_good = min(gains) >= -6 and sum(gain < 0 for gain in gains) < len(gains) // 20 and sum(gains) > 10000
    problems = [] if is_good else ["the guess costs replays"]
    # Each guess of this order is wrong, because the fourth row is a long one.
    order = (([0] * 10 + [1]) * 3 + [0] * 10 + [1] * 20) * 100
    loss = count_with_records(order) - count_with_guess(order)
    if loss > 6:
        problems.append(f"an order that defeats each guess costs {loss} replays")
    return problems


class GateNet(nn.Module):
    """A net that a replay refuses, and that notes in each forward whether the session records it."""

    def __init__(self, runs_changing_ops: bool) -> None:
        """Make the layer from a fixed seed.  With changing ops, no two forwards in a row run the same ones."""
        super().__init__()
        torch.manual_seed(11)
        self.lin = nn.Linear(WIDTH, WIDTH)
        self.runs_changing_ops = runs_changing_ops
        self.dispatch_key: Any = None
        self.gates: list[bool] = []

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Note the gate of the record, and run the layer."""
        self.gates.append(torch._C._dispatch_tls_is_dispatch_key_included(self.dispatch_key))
        hidden = self.lin(source)
        for _ in range(len(self.gates) % 7 if self.runs_changing_ops else 1):
            hidden = torch.relu(hidden)
        return hidden


def judge_refused_usual() -> list[str]:
    """Call a net whose one input is refused, and count the calls that the session records.

    The tries come after 2, 4, 8 and so on up to CALLS_BETWEEN_TRIES calls,
    whose sum is less than two times the last one.  Many more calls follow, because
    a pace that fails to hold shows late.  A net whose ops change ends each try
    after TRY_CALLS calls.
    """
    problems = []
    early, late = 2 * CALLS_BETWEEN_TRIES + WARM_CALLS, 4 * CALLS_BETWEEN_TRIES
    for runs_changing_ops, most_of_try in ((False, 1), (True, TRY_CALLS)):
        model = GateNet(runs_changing_ops)
        with CrucibleNative() as ctx, torch.no_grad():
            model.dispatch_key = ctx._dispatch_key
            ctx.enable_region_replay(model)
            for _ in range(WARM_CALLS):
                model(RARE)
                ctx.flush()
            # A net whose ops change has no region, and thus no refusal, before a few forwards with the same ops.
            if runs_changing_ops and ctx.replay_refusal is None:
                model.runs_changing_ops = False
                for _ in range(WARM_CALLS):
                    model(RARE)
                    ctx.flush()
                model.runs_changing_ops = True
            for _ in range(early):
                model(RARE)
            model.gates.clear()
            for _ in range(late):
                model(RARE)
        records = sum(model.gates)
        name = "changing ops" if runs_changing_ops else "the same ops"
        print(f"  refused usual input with {name}: {records} records in {late} late calls", flush=True)
        if ctx.replay_refusal is None or not 1 <= records <= most_of_try * (late // CALLS_BETWEEN_TRIES + 1):
            problems.append(f"{records} records in {late} late calls with {name}, after {ctx.replay_refusal!r}")
    return problems


def judge_change_of_input() -> list[str]:
    """Call a net with one refused input for a long time, and then with a good one, alone or as each n-th call.

    The session reads the input of each call, so the good input replays as a new
    one does.  A try of the refused input can end its plan two times in these calls.
    """
    problems = []
    rounds = 128
    for distance in (1, 2, 3, 4, 7, 8, 16):
        model, twin = BranchNet(BODIES["dynamic shape"][0]), BranchNet(BODIES["dynamic shape"][0])
        with CrucibleNative() as ctx, torch.no_grad():
            ctx.enable_region_replay(model)
            for call in range(WARM_CALLS + LONG_RUN):
                model(RARE)
                if call < WARM_CALLS:
                    ctx.flush()
            before = ctx.replay_outcomes[ReplayOutcome.DONE]
            for call in range(rounds):
                for _ in range(distance - 1):
                    model(RARE)
                result = model(USUAL)
                with ctx.unrecorded():
                    if not torch.equal(result, twin(USUAL)):
                        problems.append(f"call {call} with the good input gives a wrong result")
                ctx.flush()
            replays = ctx.replay_outcomes[ReplayOutcome.DONE] - before
        if replays < rounds - 3 * RESTART_CALLS:
            problems.append(f"{replays} of {rounds} calls with the good input replay, as each {distance}th call")
    return problems


class StrideNet(nn.Module):
    """A net that runs an op of a dynamic shape for one row with a gap between its elements, and else plain ops."""

    def __init__(self) -> None:
        """Make the layer from a fixed seed."""
        super().__init__()
        torch.manual_seed(11)
        self.lin = nn.Linear(WIDTH, WIDTH)

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Run the ops of the count of the rows and of the gap."""
        hidden = self.lin(source)
        if source.size(0) != 1:
            return torch.relu(hidden) * 2.0
        return hidden[hidden > 0.0].sum() if source.stride(1) == 2 else hidden * 3.0


def count_good_replays(refused_calls: int, good: torch.Tensor, calls: int, lonely_calls: int = 0
                       ) -> tuple[int, list[str]]:
    """Refuse the input of one row with a run of calls, bring the plan of the usual input back, and then call the net
    with another argument in a row.  Give the count of its replays, and the problems.

    lonely_calls is the count of the calls with the refused input that come
    alone between the usual ones before the last part.
    """
    model, twin = StrideNet(), StrideNet()
    problems = []
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        with_gap = torch.randn(1, 2 * WIDTH)[:, ::2]
        lonely = ((with_gap, 1), (USUAL, 2)) * lonely_calls
        for source, count in ((USUAL, WARM_CALLS), (with_gap, refused_calls), (USUAL, WARM_CALLS), *lonely):
            for call in range(count):
                model(source)
                if call < WARM_CALLS:
                    ctx.flush()
        if ctx.replay_refusal is None:
            problems.append("the input with a gap is not refused")
        before = ctx.replay_outcomes[ReplayOutcome.DONE]
        for call in range(calls):
            result = model(good)
            with ctx.unrecorded():
                if not torch.equal(result, twin(good)):
                    problems.append(f"call {call} gives another result than the eager forward")
            ctx.flush()
        return ctx.replay_outcomes[ReplayOutcome.DONE] - before, problems


def judge_good_again() -> list[str]:
    """Refuse an input for some calls, let its reason go away, and count the calls up to its replays.

    The next try is at most two more calls away than the input ran before.  The
    plan of the usual input refuses each call before that try.
    """
    refused_calls, calls = 40, 240
    replays, problems = count_good_replays(refused_calls, RARE, calls)
    if replays < calls - refused_calls - 2 - 2 * RESTART_CALLS:
        problems.append(f"{replays} of {calls} calls replay after the reason went away")
    # The calls that come alone count too, so the next try is due after them.
    replays, more = count_good_replays(refused_calls, RARE, calls, lonely_calls=2 * refused_calls)
    if replays < calls - RESTART_CALLS:
        more.append(f"{replays} of {calls} calls replay after many calls that came alone")
    return problems + more


def judge_third_input() -> list[str]:
    """Refuse an input for thousands of calls, and count the replays of a third input that comes after the usual one.

    The run ends in the middle between two tries, which come after 4094 and 8190
    calls.  So a call of the third input that counts as a refused one finds more
    than 3000 calls to skip.
    """
    calls = 100
    replays, problems = count_good_replays(5000, torch.randn(2, WIDTH), calls)
    if replays < calls - RESTART_CALLS:
        problems.append(f"{replays} of {calls} calls of a third input replay")
    return problems


def judge_follows() -> list[str]:
    """Call a net with a refused input at each other call, and count the sampled follows of the plan of the usual one.

    A follow that falls on a refused call would leave the plan unproven, so the
    refused calls take no place in the schedule of the follows.
    """
    problems = []
    every, rounds = 4, 256
    for first_rare in (0, 1):
        model = BranchNet(BODIES["dynamic shape"][0])
        with CrucibleNative() as ctx, torch.no_grad():
            ctx.enable_region_replay(model, ReplayFollow(first=2, every=every))
            # A run of rare calls refuses the rare input, and its tries soon come many calls apart.
            for source, calls in ((USUAL, WARM_CALLS), (RARE, LONG_RUN), (USUAL, WARM_CALLS)):
                for call in range(calls):
                    model(source)
                    if call < WARM_CALLS:
                        ctx.flush()
            before, replays = ctx.follow_counts["follow_calls"], ctx.replay_outcomes[ReplayOutcome.DONE]
            for _ in range(first_rare):
                model(USUAL)
            for _ in range(rounds):
                model(RARE)
                model(USUAL)
            follows = ctx.follow_counts["follow_calls"] - before
            replays = ctx.replay_outcomes[ReplayOutcome.DONE] - replays
        if follows < rounds // every - 1 or replays < rounds // 2:
            problems.append(f"{follows} follows and {replays} replays in {rounds} usual calls, with a follow at each "
                            f"{every}th")
    return problems


class LengthNet(nn.Module):
    """A net that gives a sum of a dynamic count of elements for each argument but one with four rows."""

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Run the ops of the count of the rows."""
        return torch.relu(source) * 2.0 if source.size(0) == 4 else source[source > 0.0].sum()


def catch_warnings() -> tuple[logging.Handler, list[str]]:
    """A handler for the log of the adapter, and the list that takes the texts of its warnings."""
    texts: list[str] = []
    handler = logging.Handler(logging.WARNING)
    handler.emit = lambda record: texts.append(record.getMessage())  # type: ignore[method-assign]
    return handler, texts


def judge_each_refused() -> list[str]:
    """Call a net with eight inputs that are all refused, and then with others, and read the end of its replay."""
    problems = []
    model = LengthNet()
    log = logging.getLogger("crucible_native")
    handler, texts = catch_warnings()
    log.addHandler(handler)
    try:
        with CrucibleNative() as ctx, torch.no_grad():
            ctx.enable_region_replay(model)
            for rows in range(10, 10 + MOST_REFUSED_INPUTS):
                for _ in range(WARM_CALLS):
                    model(torch.ones(rows, 2))
                    ctx.flush()
            prepares = sum(ctx.prepare_outcomes.values())
            for rows in (*range(40, 60), 4, 4, 4, 4, 4, 4):
                model(torch.ones(rows, 2))
                ctx.flush()
            if sum(ctx.prepare_outcomes.values()) != prepares or prepares < MOST_REFUSED_INPUTS:
                problems.append(f"{sum(ctx.prepare_outcomes.values())} prepares after the end, and {prepares} before")
    finally:
        log.removeHandler(handler)
    ends = [text for text in texts if "for the rest of the session" in text]
    if len(ends) != 1 or f"{MOST_REFUSED_INPUTS} different inputs" not in ends[0]:
        problems.append(f"the log says of the end: {ends}")
    return problems


def judge_many_rare() -> list[str]:
    """Call a net with one good input, and with 40 rare ones between its calls, and count the prepares and replays."""
    problems = []
    model = LengthNet()
    usual, rare_inputs = torch.randn(4, 2), 40
    refused = ReplayOutcome.DYNAMIC_SHAPE
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        for _ in range(WARM_CALLS):
            model(usual)
            ctx.flush()
        before = ctx.replay_outcomes[ReplayOutcome.DONE]
        for round_ in range(3):
            for rows in range(10, 10 + rare_inputs):
                for _ in range(4):
                    if not torch.equal(model(usual), torch.relu(usual) * 2.0):
                        problems.append("a usual call gives a wrong result")
                    ctx.flush()
                for _ in range(2 if round_ == 0 else 1):
                    model(torch.ones(rows, 2))
                    ctx.flush()
        replays = ctx.replay_outcomes[ReplayOutcome.DONE] - before
        prepares = ctx.prepare_outcomes[refused]
    print(f"  many rare inputs: {prepares} prepares for {rare_inputs} inputs in 160 calls, and {replays} of 480 usual "
          f"calls replay", flush=True)
    if prepares > 40:
        problems.append(f"{prepares} prepares for {rare_inputs} rare inputs")
    if replays < 240:
        problems.append(f"{replays} of 480 usual calls replay")
    return problems


class NestedNet(nn.Module):
    """A net that takes a nested tensor, and gives a tuple, which no replay gives."""

    def forward(self, source: torch.Tensor) -> tuple[torch.Tensor, torch.Tensor]:
        """Give the padded tensor two times."""
        padded = torch.nested.to_padded_tensor(source, 0.0)
        return padded, padded * 2.0


def judge_nested() -> list[str]:
    """Call a net with a nested tensor, whose shape PyTorch refuses to give.

    The input of a call reads no shape of a nested tensor, so no call raises an
    error that the eager forward does not raise.
    """
    model, twin = NestedNet(), NestedNet()
    nested = torch.nested.nested_tensor([torch.ones(2, 3), torch.ones(4, 3)])
    problems = []
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        for call in range(4 * WARM_CALLS):
            result = model(nested)
            with ctx.unrecorded():
                if not is_same(result, twin(nested)):
                    problems.append(f"call {call} gives another result than the eager forward")
            ctx.flush()
    return problems


def judge_word() -> list[str]:
    """Read the input of calls with other arguments, which each need a word of their own.

    A tensor with no plain shape gives only its kind, so one tensor of each such
    kind stands here.
    """
    dense = torch.ones(2, 3)
    calls: dict[str, tuple[torch.Tensor, ...]] = {
        "no argument": (), "dense": (dense,), "two arguments": (dense, dense), "other sizes": (torch.ones(3, 2),),
        "one dimension": (torch.ones(6),), "other element type": (dense.double(),), "coordinates": (dense.to_sparse(),),
        "compressed rows": (dense.to_sparse_csr(),), "meta": (torch.ones(2, 3, device="meta"),),
        "zero": (torch._efficientzerotensor(2, 3),),
        "nested": (torch.nested.nested_tensor([torch.ones(3), torch.ones(2)]),),
    }
    with CrucibleNative() as ctx, torch.no_grad():
        input_of = ctx._dispatch.replay_module().input_of
        words = {name: input_of(*args) for name, args in calls.items()}
        again = {name: input_of(*args) for name, args in calls.items()}
    problems = [f"{name} is no plain call" for name, word in words.items() if word == 0]
    problems += [f"{name} gives two words" for name, word in words.items() if word != again[name]]
    if len(set(words.values())) != len(words):
        problems.append(f"two calls share a word: {words}")
    return problems


def find_warnings(body: str) -> list[str]:
    """The warnings about a rare input whose forward runs a body, after some calls with the usual one."""
    model = BranchNet(BODIES[body][0])
    log = logging.getLogger("crucible_native")
    handler, texts = catch_warnings()
    log.addHandler(handler)
    try:
        with CrucibleNative() as ctx, torch.no_grad():
            ctx.enable_region_replay(model)
            for call in range(2 * WARM_CALLS):
                model(USUAL if call < WARM_CALLS else RARE)
                ctx.flush()
    finally:
        log.removeHandler(handler)
    return [text for text in texts if "BranchNet like this one, with the sizes [1, 8], run eagerly" in text]


def judge_text() -> list[str]:
    """Read the warning of a refused input, for a reason in its ops and for one in the code of the forward."""
    problems = []
    promise = "Calls with other sizes can still replay"
    for body, parts in (("dynamic shape", ("aten::index", "DYNAMIC_SHAPE", promise)),
                        ("module random", ("random.random",))):
        found = find_warnings(body)
        if len(found) != 1 or not all(part in found[0] for part in ("test_input_refusals.py:", *parts)) or (
                promise in found[0]) != (promise in parts):
            problems.append(f"the log holds for {body}: {found}")
    handler, texts = catch_warnings()
    log = logging.getLogger("crucible_native")
    log.addHandler(handler)
    try:
        for model, inputs in ((BranchNet(BODIES["dynamic shape"][0]), [USUAL] * 6),
                              (LengthNet(), [torch.ones(rows, 2) for rows in range(10, 30)])):
            texts.clear()
            with CrucibleNative() as ctx, torch.no_grad():
                ctx.enable_region_replay(model)
                for call, source in enumerate(one for one in inputs for _ in range(2 * WARM_CALLS)):
                    if call % WARM_CALLS == 0 and isinstance(model, BranchNet):
                        model.is_rare = not model.is_rare
                    model(torch.ones(4, 2) if isinstance(model, LengthNet) and call < WARM_CALLS else source)
                    ctx.flush()
            named = sum("like this one" in text for text in texts)
            most = 1 if isinstance(model, BranchNet) else MOST_REFUSED_INPUTS
            if named != most:
                problems.append(f"{type(model).__name__}: {named} warnings name an input, and not {most}")
    finally:
        log.removeHandler(handler)
    return problems


CASES: dict[str, Callable[[], list[str]]] = {
    f"{body}, {place}": lambda body=body, place=place: judge_rare(body, place) for body in BODIES for place in PLACES
} | {
    "divergent": judge_divergent,
    "orders": judge_orders,
    "region": judge_region,
    "first trace": judge_first_trace,
    "guess": judge_guess,
    "one input": judge_one_input,
    "refused usual": judge_refused_usual,
    "change of the input": judge_change_of_input,
    "good again": judge_good_again,
    "third input": judge_third_input,
    "follows": judge_follows,
    "each refused": judge_each_refused,
    "many rare": judge_many_rare,
    "nested": judge_nested,
    "word": judge_word,
    "text": judge_text,
}


def main(names: list[str]) -> int:
    """Run the named cases, or each case (run_cases)."""
    torch.set_num_threads(1)
    return run_cases("test_input_refusals", CASES, names)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

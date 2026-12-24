#!/usr/bin/env python3
"""A model replays inside the loops of a normal program, which runs other ops between two calls.

An eager forward marks its entry and its exit (ForwardMark of
crucible_native.py), so a region is one forward, and the ops between two
forwards are part of no region.  Each case runs a loop, compares each result
with a twin that no session knows, and counts the replays.

    between    an argmax, a loss, a read by .numpy(), a new random input, and
               ops that change at each call run between two calls
    short      a forward of one op and one of three ops
    nested     a forward that calls its own model, and a wrapped model inside
               another wrapped model: the outer model replays
    turns      a second model that no one wrapped runs after each call, one
               model runs two times before the loss, and two sizes take turns
    errors     a forward raises an error now and then.  With the sizes of the
               other calls the region stays, and the calls replay again after
               one verify.  With another width the session records a new region
    training   a loop with a backward and a step has a region, with a wrapped
               model and with none, and the calls with no grad after it replay
    teacher    the forwards of a teacher under no_grad belong to the region of
               the training iteration, with each wrap of the two models.  So
               do those of a teacher that has a plan from an evaluation loop,
               and the plan answers the evaluation loop after the training
"""

from __future__ import annotations

import sys
from collections.abc import Callable
from pathlib import Path
from typing import Any, NamedTuple

import torch
from torch import nn
from torch.nn import functional

sys.path.insert(0, str(Path(__file__).resolve().parent))

from crucible_native import CrucibleNative, ReplayFollow, ReplayOutcome

WIDTH = 8
CALLS = 60
# The calls of a loop that the first region and the first plan take.
WARM_CALLS = 20
INPUTS = [torch.randn(4, WIDTH, generator=torch.Generator().manual_seed(300 + call)) for call in range(CALLS)]
SMALL = [source[:2] for source in INPUTS]
LABELS = torch.arange(4) % WIDTH


class Net(nn.Module):
    """Two linear layers with a relu between them, and an error on demand."""

    def __init__(self, seed: int) -> None:
        """Make the layers from the seed."""
        super().__init__()
        torch.manual_seed(seed)
        self.first = nn.Linear(WIDTH, WIDTH)
        self.last = nn.Linear(WIDTH, WIDTH)

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Run the layers."""
        return self.last(functional.relu(self.first(source)))


class OneOp(nn.Module):
    """A forward of one op."""

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Run a tanh."""
        return torch.tanh(source)


class ThreeOps(nn.Module):
    """A forward of three ops."""

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Run a tanh, a product and a sum."""
        return torch.tanh(source) * 2.0 + 1.0


class CheckedNet(Net):
    """A net that looks each number of the source up in a table, in the middle of its forward."""

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Give the layers the rows of the first weight at the first column of the source."""
        rows = functional.embedding((source[:, 0] * 2.0).long(), self.first.weight)
        return super().forward(rows)


class RecursiveNet(Net):
    """A net whose forward calls the net again on two rows."""

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Run the layers, and for a whole source add the result of the net on its first two rows."""
        result = super().forward(source)
        return result + self(source[:2]).sum(0) if source.size(0) > 2 else result


class OuterNet(nn.Module):
    """A net that holds another net."""

    def __init__(self) -> None:
        """Make the inner net and one layer."""
        super().__init__()
        self.inner = Net(1)
        self.layer = nn.Linear(WIDTH, WIDTH)

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Run the inner net, and then the layer."""
        return self.layer(self.inner(source))


def run_alone(model: nn.Module, call: int) -> tuple[Any, ...]:
    """Call the model, and run nothing else."""
    return (model(INPUTS[call]),)


def run_argmax(model: nn.Module, call: int) -> tuple[Any, ...]:
    """Call the model, and take the argmax."""
    return (model(INPUTS[call]).argmax(-1),)


def run_evaluation(model: nn.Module, call: int) -> tuple[Any, ...]:
    """Call the model, and compute the loss, the argmax and an array of NumPy, as an evaluation does."""
    logits = model(INPUTS[call])
    loss = functional.cross_entropy(logits, LABELS)
    return logits, loss, torch.from_numpy(logits.argmax(-1).numpy().copy())


def run_random_input(model: nn.Module, call: int) -> tuple[Any, ...]:
    """Draw the input of the call right before it."""
    torch.manual_seed(call)
    return (model(torch.randn(4, WIDTH)),)


def run_changing_ops(model: nn.Module, call: int) -> tuple[Any, ...]:
    """Call the model, and run another count of ops after each call."""
    result = model(INPUTS[call])
    for _ in range(call % 5):
        result = result * 0.5
    return (result,)


def run_two_calls(model: nn.Module, call: int) -> tuple[Any, ...]:
    """Call the model on two inputs before one loss."""
    first, second = model(INPUTS[call]), model(INPUTS[-call])
    return first, second, functional.mse_loss(first, second)


def run_two_sizes(model: nn.Module, call: int) -> tuple[Any, ...]:
    """Call the model on two sizes in turns."""
    return model(INPUTS[call]), model(SMALL[call])


def run_with_error(model: nn.Module, call: int, bad: torch.Tensor) -> None:
    """Before each tenth call, call the model on an input that raises an error in the middle of the forward."""
    if call % 10 != 9:
        return
    try:
        model(bad)
    except (RuntimeError, IndexError):
        return
    raise AssertionError("the forward takes the wrong input")


def run_with_bad_numbers(model: nn.Module, call: int) -> tuple[Any, ...]:
    """Call the model on the numbers of rows, and now and then on numbers that the table does not hold."""
    run_with_error(model, call, torch.full((4, 1), 99.0))
    return (model((INPUTS[call][:, :1].abs() * 10).remainder(WIDTH / 2)),)


def run_with_bad_width(model: nn.Module, call: int) -> tuple[Any, ...]:
    """Call the model, and now and then on an input of another width."""
    run_with_error(model, call, torch.ones(4, WIDTH + 1))
    return (model(INPUTS[call]),)


class Case(NamedTuple):
    """One loop: how to make its model, its body, and the least share of the calls after the warm-up that replay.

    A body gets the model and the index of the call, and gives its results.  A
    second model that no one wrapped is part of the body.
    """

    make: Callable[[], nn.Module]
    body: Callable[[nn.Module, int], tuple[Any, ...]]
    share: float = 0.9


SECOND = Net(7)

CASES: dict[str, Case] = {
    "forward alone": Case(lambda: Net(1), run_alone),
    "argmax": Case(lambda: Net(1), run_argmax),
    "loss, argmax and numpy": Case(lambda: Net(1), run_evaluation),
    "new random input": Case(lambda: Net(1), run_random_input),
    "ops that change": Case(lambda: Net(1), run_changing_ops),
    "forward of one op": Case(OneOp, run_argmax),
    "forward of three ops": Case(ThreeOps, run_argmax),
    "forward that calls its model": Case(lambda: RecursiveNet(1), run_argmax),
    "second model that no one wrapped": Case(lambda: Net(1), lambda model, call: (SECOND(model(INPUTS[call])),)),
    "two calls before the loss": Case(lambda: Net(1), run_two_calls),
    "two sizes in turns": Case(lambda: Net(1), run_two_sizes, 0.0),
    # An error of a kernel drops the plan, so the next calls verify and follow.
    "errors on the numbers of an input": Case(lambda: CheckedNet(1), run_with_bad_numbers, 0.4),
    "errors on the width of an input": Case(lambda: Net(1), run_with_bad_width, 0.3),
}


def are_equal(results: tuple[Any, ...], expected: tuple[Any, ...]) -> bool:
    """True when each result has the bits of the expected one."""
    return len(results) == len(expected) and all(map(torch.equal, results, expected))


def judge_loop(case: Case) -> list[str]:
    """Run the loop of a case in a session, and return one line for each problem."""
    torch.manual_seed(5)
    model = case.make().eval()
    torch.manual_seed(5)
    twin = case.make().eval()
    with torch.no_grad():
        expected = [case.body(twin, call) for call in range(CALLS)]
    wrong = 0
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        for call in range(CALLS):
            if call == WARM_CALLS:
                before = ctx.replay_outcomes[ReplayOutcome.DONE]
            results = case.body(model, call)
            ctx.flush()
            with ctx.unrecorded():
                wrong += not are_equal(results, expected[call])
        replays = ctx.replay_outcomes[ReplayOutcome.DONE] - before
        divergences = ctx.follow_counts["follow_divergences"]
    problems = [f"{wrong} of {CALLS} calls give a wrong result"] if wrong else []
    if divergences:
        problems.append(f"{divergences} follows diverged")
    if replays < case.share * (CALLS - WARM_CALLS):
        problems.append(f"{replays} replays in {CALLS - WARM_CALLS} calls")
    return problems


def judge_wrapped_parts() -> list[str]:
    """Wrap a model and a model inside it, and call the outer one: it replays, and each result is right."""
    torch.manual_seed(5)
    model = OuterNet().eval()
    torch.manual_seed(5)
    twin = OuterNet().eval()
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model.inner)
        ctx.enable_region_replay(model)
        problems = []
        for source in INPUTS:
            result = model(source)
            ctx.flush()
            with ctx.unrecorded():
                if not torch.equal(result, twin(source)):
                    problems.append("a call gives a wrong result")
        if ctx.replay_outcomes[ReplayOutcome.DONE] < CALLS - WARM_CALLS:
            problems.append(f"{ctx.replay_outcomes[ReplayOutcome.DONE]} replays in {CALLS} calls")
    return problems


def train(is_replayed: bool) -> tuple[int, int]:
    """Train a model for some steps, then call it with no grad.

    Returns:
        The content hash of the region of the training, and the replays of the calls after it
    """
    model = Net(3)
    optimizer = torch.optim.SGD(model.parameters(), lr=0.01)
    with CrucibleNative() as ctx:
        if is_replayed:
            ctx.enable_region_replay(model)
        for source in INPUTS[:12]:
            optimizer.zero_grad(set_to_none=False)
            functional.cross_entropy(model(source), LABELS).backward()
            optimizer.step()
            ctx.flush()
        trained = ctx.active_content_hash() if ctx.is_compiled() else 0
        with torch.no_grad():
            for source in INPUTS:
                model(source).argmax(-1)
                ctx.flush()
        return trained, ctx.replay_outcomes[ReplayOutcome.DONE]


def judge_training() -> list[str]:
    """Train a model with a wrap and one with none, and count the replays of the calls after the training."""
    plain, _ = train(is_replayed=False)
    trained, replays = train(is_replayed=True)
    problems = [] if plain != 0 and trained != 0 else ["the training gives no region"]
    if replays < CALLS // 2:
        problems.append(f"{replays} replays in {CALLS} calls after the training")
    return problems


def distill(teacher_calls: int, wrapped: tuple[bool, bool]) -> tuple[int, bool]:
    """Train a student on the results of a teacher, which runs under no_grad in each iteration.

    Args:
        teacher_calls: The forwards of the teacher in one iteration
        wrapped: Whether the session wraps the student, and whether it wraps the teacher

    Returns:
        The ops of the region, and whether the Vigil replays it
    """
    student, teacher = Net(3), Net(4)
    optimizer = torch.optim.SGD(student.parameters(), lr=0.01)
    with CrucibleNative() as ctx:
        for model, is_wrapped in zip((student, teacher), wrapped, strict=True):
            if is_wrapped:
                ctx.enable_region_replay(model)
        for source in INPUTS[:20]:
            result = student(source)
            with torch.no_grad():
                targets = [teacher(source * scale) for scale in range(1, 1 + teacher_calls)]
            sum(functional.mse_loss(result, target) for target in targets).backward()
            optimizer.step()
            optimizer.zero_grad()
            ctx.flush()
        status = ctx.status()
        return status.active_num_ops, bool(status.is_compiled)


def judge_teacher() -> list[str]:
    """Compare the region of each training loop with a teacher with the region of the loop that wraps no model."""
    problems = []
    for teacher_calls in (1, 2):
        plain = distill(teacher_calls, (False, False))
        if not plain[1]:
            problems.append("the Vigil does not replay the iteration with no wrap")
        for wrapped in ((False, True), (True, False), (True, True)):
            found = distill(teacher_calls, wrapped)
            if found != plain:
                problems.append(f"with {teacher_calls} calls of the teacher and the wraps {wrapped}, the ops and the "
                                f"replay are {found}, not {plain}")
    return problems


def distill_in_rounds(is_first: bool, is_wrapped: bool) -> tuple[list[int], list[str]]:
    """Evaluate a teacher, and train a student on its results, two times.

    Args:
        is_first: True for a teacher that runs before the student in each iteration
        is_wrapped: Whether the session wraps the teacher.  A follow then comes
            after each few calls, and none may take the ops of the training for
            a divergence of the plan

    Returns:
        The ops of the region of each training, or 0 for one that the Vigil
        does not replay, and one line for each problem
    """
    student, teacher, twin = Net(3), Net(4), Net(4)
    optimizer = torch.optim.SGD(student.parameters(), lr=0.01)
    region_ops, problems = [], []

    def call_teacher(source: torch.Tensor) -> torch.Tensor:
        """The result of the teacher, compared with the one of its twin."""
        with torch.no_grad():
            target = teacher(source)
            with ctx.unrecorded():
                if not torch.equal(target, twin(source)):
                    problems.append("the teacher gives a wrong result")
        return target

    with CrucibleNative() as ctx:
        if is_wrapped:
            ctx.enable_region_replay(teacher, ReplayFollow(every=4))
        for _ in range(2):
            replays = ctx.replay_outcomes[ReplayOutcome.DONE]
            for source in INPUTS:
                call_teacher(source)
                ctx.flush()
            # Each fourth call is a follow.
            if is_wrapped and ctx.replay_outcomes[ReplayOutcome.DONE] - replays < (CALLS - WARM_CALLS) * 3 // 4:
                problems.append("the teacher does not replay in an evaluation loop")
            for source in INPUTS[:20]:
                target = call_teacher(source) if is_first else None
                result = student(source)
                functional.mse_loss(result, call_teacher(source) if target is None else target).backward()
                optimizer.step()
                optimizer.zero_grad()
                ctx.flush()
            region_ops.append(ctx.active_num_ops() if ctx.is_compiled() else 0)
        if ctx.follow_counts["follow_divergences"] != 0:
            problems.append(f"{ctx.follow_counts['follow_divergences']} follows diverge")
        if ctx.prepare_outcomes[ReplayOutcome.DONE] != int(is_wrapped):
            problems.append(f"the session prepares {ctx.prepare_outcomes[ReplayOutcome.DONE]} plans for one teacher")
    return region_ops, problems


def judge_planned_teacher(is_first: bool) -> list[str]:
    """Compare the regions of a training with a teacher that has a plan with those of a teacher that no one wrapped."""
    plain, _ = distill_in_rounds(is_first, is_wrapped=False)
    found, problems = distill_in_rounds(is_first, is_wrapped=True)
    if found != plain or 0 in found:
        problems.append(f"the regions of the training have {found} ops, not {plain}")
    return problems


def main(names: list[str]) -> int:
    """Run the named cases, or each case, and return 0 when no case has a problem and each name is a case."""
    torch.set_num_threads(1)
    judges: dict[str, Callable[[], list[str]]] = {name: lambda case=case: judge_loop(case) for name, case in CASES.items()}
    judges |= {"wrapped model in a wrapped model": judge_wrapped_parts, "training": judge_training,
               "teacher": judge_teacher,
               "teacher with a plan, before the student": lambda: judge_planned_teacher(is_first=True),
               "teacher with a plan, after the student": lambda: judge_planned_teacher(is_first=False)}
    chosen = {name: judge for name, judge in judges.items() if not names or name in names}
    has_problem = not chosen.keys() >= set(names)
    if has_problem:
        print(f"  FAIL: no case has the name {sorted(set(names) - chosen.keys())}", flush=True)
    for name, judge in chosen.items():
        for problem in dict.fromkeys(judge()):
            has_problem = True
            print(f"  FAIL: {name}: {problem}", flush=True)
    if not has_problem:
        print(f"test_evaluation_loops: each of the {len(chosen)} cases passed", flush=True)
    return int(has_problem)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

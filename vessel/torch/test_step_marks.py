#!/usr/bin/env python3
"""A training loop cuts its iterations at the step of its optimizer.

A session puts a global step post hook of the optimizers of PyTorch in place.
The hook marks the end of each step on the Vigil, and the iteration detector
cuts the iterations at these marks first.  So the region of a training loop
starts at the first op after a step, and the replay cursor reads zero right
after that step.

The detector cannot know that marks come, so the periodicity of the stream
can give a boundary in the first iteration, before the first step.  The
region that replays comes from the step marks.  With two steps in one
iteration, the region starts after the step that confirms the period first.
The replay gives the ops to no detector, so the counts of the boundaries stay
as they are at the first replay.  The checks:

    hooks          two sessions in turn: each session adds one hook and
                   removes its own, so no hook stays after both
    other thread   a step on a thread that holds no Vigil raises nothing and
                   marks nothing
    three layers   a model of three equal hidden layers, one SGD step
    two models     two models and one optimizer over both, and two models
                   with one optimizer each (two marks in each iteration)
    accumulation   four forwards and backwards, then one step
    by hand        a loop that updates its parameters by hand and calls
                   mark_iteration in place of a step
    no marks       a loop with no optimizer and no mark: the periodicity of
                   the stream gives the boundaries

Usage:
    python test_step_marks.py

Exit 0 when each check passes, 1 otherwise.
"""

from __future__ import annotations

import sys
import threading
from collections.abc import Callable
from pathlib import Path

# A caller starts this file by its path, so the vessel directory is not always
# on the import path.
sys.path.insert(0, str(Path(__file__).resolve().parent))

import torch  # noqa: E402
from torch import nn  # noqa: E402
from torch.optim import optimizer as optimizer_hooks  # noqa: E402

from crucible_native import CrucibleNative  # noqa: E402

# One intra-op thread and one inter-op thread, so that each run takes the same
# kernels of PyTorch and gives the same ops.
torch.set_num_threads(1)
torch.set_num_interop_threads(1)
torch.manual_seed(7)

# The most iterations of a loop before its region must replay.
MAX_ITERATIONS = 64
# The iterations after the first replay in which the checks read the cursor at
# each step.
HOLD_ITERATIONS = 4
WIDTH = 16
BATCH = 4

# The call after each step of an iteration.  The check reads the cursor there.
OnStep = Callable[[], None]
# The maker of one iteration of a loop, from the session of the check and the
# call after each step.
MakeStep = Callable[[Callable[[], CrucibleNative], OnStep], Callable[[], None]]


def layered_model(hidden_layers: int) -> nn.Module:
    """Give a model of equal hidden layers of WIDTH and a head of 4 outputs."""
    layers: list[nn.Module] = []
    for _ in range(hidden_layers):
        layers += [nn.Linear(WIDTH, WIDTH), nn.ReLU()]
    layers.append(nn.Linear(WIDTH, 4))
    return nn.Sequential(*layers)


def sgd(*models: nn.Module) -> torch.optim.Optimizer:
    """Give one SGD optimizer over the parameters of each model."""
    return torch.optim.SGD([parameter for model in models for parameter in model.parameters()], lr=0.01)


def train_loop(models: list[nn.Module], optimizers: list[torch.optim.Optimizer], micro_batches: int) -> MakeStep:
    """Give the maker of one iteration: MICRO_BATCHES forwards and backwards of each model, then each step."""
    inputs = torch.randn(BATCH, WIDTH)
    target = torch.randn(BATCH, 4)
    loss_fn = nn.MSELoss()

    def make(ctx_of: Callable[[], CrucibleNative], on_step: OnStep) -> Callable[[], None]:
        del ctx_of

        def step() -> None:
            for optimizer in optimizers:
                optimizer.zero_grad(set_to_none=True)
            for _ in range(micro_batches):
                for model in models:
                    loss_fn(model(inputs), target).backward()
            for optimizer in optimizers:
                optimizer.step()
                on_step()

        return step

    return make


def hand_loop(model: nn.Module) -> MakeStep:
    """Give the maker of one iteration that updates the parameters by hand and marks its end on the session."""
    inputs = torch.randn(BATCH, WIDTH)
    target = torch.randn(BATCH, 4)
    loss_fn = nn.MSELoss()

    def make(ctx_of: Callable[[], CrucibleNative], on_step: OnStep) -> Callable[[], None]:
        def step() -> None:
            for parameter in model.parameters():
                parameter.grad = None
            loss_fn(model(inputs), target).backward()
            with torch.no_grad():
                for parameter in model.parameters():
                    parameter -= 0.01 * parameter.grad
            ctx_of().mark_iteration()
            on_step()

        return step

    return make


def check_marked_loop(name: str, make_step: MakeStep) -> list[str]:
    """Record the loop until it replays, and give a line for each check of the marks that fails.

    The cursors of the steps of each iteration of the replay must hold a zero,
    at the same step in each iteration.
    """
    with CrucibleNative() as ctx:
        cursors: list[int] = []
        is_reading = [False]

        def on_step() -> None:
            if is_reading[0]:
                cursors.append(ctx.status().replay_cursor)

        step = make_step(lambda: ctx, on_step)
        for _ in range(MAX_ITERATIONS):
            step()
            ctx.flush()
            if ctx.is_compiled():
                break
        first = ctx.status()
        if not ctx.is_compiled():
            return [(f"{name}: no replay after {MAX_ITERATIONS} iterations ({first.step_mark_boundaries} step "
                     f"boundaries, {first.periodicity_boundaries} of the periodicity)")]
        problems = []
        if first.step_mark_boundaries == 0:
            problems.append(f"{name}: the step marks gave no boundary before the replay")
        if first.forward_mark_boundaries != 0:
            problems.append(f"{name}: {first.forward_mark_boundaries} boundaries of forward marks")
        is_reading[0] = True
        iterations: list[list[int]] = []
        for _ in range(HOLD_ITERATIONS):
            cursors.clear()
            step()
            iterations.append(list(cursors))
        ctx.flush()
        last = ctx.status()
        if not ctx.is_compiled() or last.diverged_count != first.diverged_count:
            problems.append(f"{name}: the region did not hold for {HOLD_ITERATIONS} iterations")
        if 0 not in iterations[0] or any(cursors_of_steps != iterations[0] for cursors_of_steps in iterations):
            problems.append(f"{name}: the cursors at the steps of the iterations of the replay are {iterations}, so "
                            f"the region does not start at one step")
        return problems


def check_unmarked_loop() -> list[str]:
    """Record a loop with no optimizer and no mark, and give a line when its boundaries come from a mark."""
    model = layered_model(2)
    inputs = torch.randn(BATCH, WIDTH)
    with CrucibleNative() as ctx:
        for _ in range(MAX_ITERATIONS):
            with torch.no_grad():
                model(inputs)
            ctx.flush()
            if ctx.status().bg_iterations >= 2:
                break
        status = ctx.status()
        if status.periodicity_boundaries == 0:
            return [f"no marks: no boundary of the periodicity after {MAX_ITERATIONS} iterations"]
        if status.step_mark_boundaries != 0 or status.forward_mark_boundaries != 0:
            return ["no marks: a boundary came from a mark, and the loop gives none"]
        return []


def check_hooks() -> list[str]:
    """Open two sessions in turn, and give a line when a session leaves its step hook behind."""
    hooks = optimizer_hooks._global_optimizer_post_hooks
    before = len(hooks)
    problems = []
    for session in range(2):
        with CrucibleNative():
            if len(hooks) != before + 1:
                problems.append(f"hooks: session {session} holds {len(hooks) - before} step hooks, not one")
        if len(hooks) != before:
            problems.append(f"hooks: after session {session}, {len(hooks) - before} step hooks stay")
    return problems


def check_step_on_another_thread() -> list[str]:
    """Step an optimizer on a second thread while a session lives, and give a line when the step raises or marks."""
    model = layered_model(1)
    optimizer = sgd(model)
    for parameter in model.parameters():
        parameter.grad = torch.ones_like(parameter)
    errors: list[BaseException] = []

    def step_elsewhere() -> None:
        try:
            optimizer.step()
        except BaseException as error:  # noqa: BLE001 -- the check reports each error of the thread
            errors.append(error)

    with CrucibleNative() as ctx:
        before = ctx.status().step_mark_boundaries
        worker = threading.Thread(target=step_elsewhere)
        worker.start()
        worker.join()
        ctx.flush()
        after = ctx.status().step_mark_boundaries
    if errors:
        return [f"another thread: the step raised {errors[0]!r}"]
    if after != before:
        return ["another thread: the step of another thread gave a boundary"]
    return []


def main() -> int:
    """Run each check and report."""
    three = layered_model(3)
    shared_a, shared_b = layered_model(1), layered_model(2)
    pair_a, pair_b = layered_model(1), layered_model(2)
    accumulated = layered_model(2)
    problems = (check_hooks()
                + check_step_on_another_thread()
                + check_marked_loop("three layers", train_loop([three], [sgd(three)], 1))
                + check_marked_loop("two models, one optimizer",
                                    train_loop([shared_a, shared_b], [sgd(shared_a, shared_b)], 1))
                + check_marked_loop("two models, two optimizers",
                                    train_loop([pair_a, pair_b], [sgd(pair_a), sgd(pair_b)], 1))
                + check_marked_loop("accumulation", train_loop([accumulated], [sgd(accumulated)], 4))
                + check_marked_loop("by hand", hand_loop(layered_model(2)))
                + check_unmarked_loop())
    for line in problems:
        print(f"  FAIL: {line}")
    if problems:
        return 1
    print("test_step_marks: each check passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())

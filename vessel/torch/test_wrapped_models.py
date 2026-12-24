#!/usr/bin/env python3
"""The forward that a session puts on a model belongs to that model alone.

A session puts a forward of its own on the attached model and on each model of
enable_region_replay (SessionForward of crucible_native.py).  Two models of one
architecture give regions of one content hash, and a copy of a model takes over
the __dict__ of the original.  Neither one tells which model a call runs.  Each
case compares each result with a twin that no session knows.

    models     two wrapped models of one architecture, called in blocks, in
               turns, and one of them one time between the calls of the other
    refused    a refusal of one model leaves the replay of the other one
    copies     a deepcopy with other weights, before a plan and with one, the
               copy of a copy, a copy of an attached model, a copy of a model
               whose forward the program replaced or whose class copies itself,
               and a shallow copy with another number
    saved      pickle and torch.save write a wrapped model, and the loaded
               model runs its own forward
    swapped    a call of torch.func.functional_call, and a replica of
               nn.DataParallel, run the weights that the program gives them,
               also for a model whose forward the program replaced
    threads    a call on another thread than the one of the session runs
               eagerly, raises no error, and stops no replay of the session.
               It gives no mark, so the session records and replays as it does
               with no second thread.
               The library refuses a session on a second thread, and the model
               of that thread stays as it was
    marks      a mark with a word that is no number of 64 bits raises the
               error of its first such word
    nested     a forward that calls its own model, and a wrapped model inside
               another wrapped model, raise no error
    restored   the end of the session gives each model the forward that it had,
               also when another session on the model began later
"""

from __future__ import annotations

import copy
import copyreg
import functools
import io
import pickle
import sys
import threading
from collections.abc import Callable
from pathlib import Path
from typing import Any

import torch
from torch import nn
from torch.func import functional_call
from torch.nn import functional

sys.path.insert(0, str(Path(__file__).resolve().parent))

from crucible_native import (
    CrucibleNative, CrucibleWrongThreadError, ForwardMark, HandleStatus, ReplayOutcome, SessionForward, attach)

WIDTH = 8
CALLS = 120
WARM_CALLS = 24
INPUTS = [torch.randn(4, WIDTH, generator=torch.Generator().manual_seed(100 + call)) for call in range(CALLS)]


class Net(nn.Module):
    """Two linear layers with a relu between them."""

    def __init__(self, seed: int) -> None:
        """Make the layers from the seed."""
        super().__init__()
        torch.manual_seed(seed)
        self.first = nn.Linear(WIDTH, WIDTH)
        self.last = nn.Linear(WIDTH, WIDTH)

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Run the layers."""
        return self.last(functional.relu(self.first(source)))


class DrawingNet(Net):
    """A net whose forward draws random numbers, which a replay refuses."""

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Run the layers on a source with noise of the size zero."""
        return super().forward(source + 0.0 * torch.rand_like(source))


class RecursiveNet(Net):
    """A net whose forward calls the net again on a smaller source."""

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Run the layers, and for a whole source add the result of the net on its first two rows."""
        result = super().forward(source)
        return result + self(source[:2]).sum(0) if source.size(0) > 2 else result


class ScaledNet(Net):
    """A net with a number of its own, which a shallow copy can change alone."""

    def __init__(self, seed: int) -> None:
        """Make the layers from the seed, and a scale of one."""
        super().__init__(seed)
        self.scale = 1.0

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Run the layers, and scale the result."""
        return super().forward(source) * self.scale


class SelfCopyingNet(Net):
    """A net whose class copies the __dict__ itself, so no copy of it asks copyreg."""

    def __deepcopy__(self, memo: dict[int, Any]) -> SelfCopyingNet:
        """Copy each entry of the __dict__."""
        copied = type(self).__new__(type(self))
        memo[id(self)] = copied
        copied.__dict__.update({name: copy.deepcopy(value, memo) for name, value in vars(self).items()})
        return copied


class OuterNet(nn.Module):
    """A net that holds another net."""

    def __init__(self, inner: nn.Module) -> None:
        """Keep the inner net, and make one layer."""
        super().__init__()
        torch.manual_seed(5)
        self.inner = inner
        self.layer = nn.Linear(WIDTH, WIDTH)

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Run the inner net, and then the layer."""
        return self.layer(self.inner(source))


def is_right(ctx: CrucibleNative, result: torch.Tensor, twin: Callable[[torch.Tensor], torch.Tensor],
             source: torch.Tensor) -> bool:
    """True when result has the bits of the forward of the twin, which runs with no record."""
    with ctx.unrecorded():
        return torch.equal(result, twin(source))


def find_missing_plan(ctx: CrucibleNative) -> list[str]:
    """One problem when the last wrapped model has no plan, because a copy of it then shows nothing of the plan."""
    return [] if ctx.replay_counts()["plans"] == 1 else ["the model has no plan before the copy"]


def halve(model: nn.Module) -> None:
    """Make each weight of the model half of its value."""
    with torch.no_grad():
        for weight in model.parameters():
            weight.mul_(0.5)


def judge_order(order: Callable[[int], bool], first_model: Callable[[int], nn.Module] = Net) -> list[str]:
    """Call two wrapped models in an order, and return one line for each problem.

    order is True for a call of the second model.  Each input goes to two
    calls in a row, because a plan answers a call with the bytes of its prepare
    with no follow before it.
    """
    models, twins = (first_model(1), Net(2)), (first_model(1), Net(2))
    wrong = [0, 0]
    with CrucibleNative() as ctx, torch.no_grad():
        for model in models:
            ctx.enable_region_replay(model)
        for call in range(CALLS):
            which = int(order(call))
            source = INPUTS[call // 2]
            result = models[which](source)
            ctx.flush()
            wrong[which] += not is_right(ctx, result, twins[which], source)
        replays = ctx.replay_outcomes[ReplayOutcome.DONE]
        divergences = ctx.follow_counts["follow_divergences"]
    problems = [f"{count} calls of the model {which} give a wrong result" for which, count in enumerate(wrong) if count]
    if divergences:
        problems.append(f"{divergences} follows diverged")
    if not replays:
        problems.append("no call replays")
    return problems


def judge_copy(calls: int, copies: int = 1, is_attached: bool = False, is_patched: bool = False,
               make: Callable[[int], Net] = Net) -> list[str]:
    """Copy a model of a session after some calls, give the copy other weights, and compare the two models.

    copies is the length of the chain of the copies.  An attached model holds
    the compile mark, and with no call it has no replay.  A patched model has a
    forward of the program before the session.  It is a functools.partial,
    which the walk of the pins does not enter, so the model gets no plan.
    """
    model, twin, copied_twin = make(1), make(1), make(1)
    halve(copied_twin)
    if is_patched:
        for net in (model, twin, copied_twin):
            net.forward = functools.partial(run_doubled, net)
    problems = []
    with attach(model) if is_attached else CrucibleNative() as ctx, torch.no_grad():
        if not is_attached or calls:
            ctx.enable_region_replay(model)
        for call in range(calls):
            model(INPUTS[call])
            ctx.flush()
        if calls and not is_patched:
            problems += find_missing_plan(ctx)
        copied = model
        for _ in range(copies):
            copied = copy.deepcopy(copied)
        halve(copied)
        for source in INPUTS[-3:]:
            if not is_right(ctx, copied(source), copied_twin, source):
                problems.append("the copy gives a wrong result")
            if not is_right(ctx, model(source), twin, source):
                problems.append("the original gives a wrong result")
    if not torch.equal(copied(INPUTS[0]), copied_twin(INPUTS[0])):
        problems.append("the copy gives a wrong result after the session")
    return problems


def judge_shallow(is_attached: bool) -> list[str]:
    """Take a shallow copy of a model that has a plan or the compile mark, and change a number of the copy alone."""
    model, twin = ScaledNet(1), ScaledNet(1)
    twin.scale = 3.0
    with attach(model) if is_attached else CrucibleNative() as ctx, torch.no_grad():
        if not is_attached:
            ctx.enable_region_replay(model)
        for call in range(WARM_CALLS):
            model(INPUTS[call])
            ctx.flush()
        problems = [] if is_attached else find_missing_plan(ctx)
        copied = copy.copy(model)
        copied.scale = 3.0
        if not is_right(ctx, copied(INPUTS[0]), twin, INPUTS[0]):
            problems.append("the copy gives a wrong result")
    if not torch.equal(copied(INPUTS[0]), twin(INPUTS[0])):
        problems.append("the copy gives a wrong result after the session")
    return problems


def judge_outer_copy() -> list[str]:
    """Copy a model that holds a wrapped model, and give the copy other weights."""
    outer, twin = OuterNet(Net(1)), OuterNet(Net(1))
    halve(twin)
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(outer.inner)
        copied = copy.deepcopy(outer)
        halve(copied)
        return [] if is_right(ctx, copied(INPUTS[0]), twin, INPUTS[0]) else ["the copy gives a wrong result"]


def judge_reducer() -> list[str]:
    """A function that the program gave copyreg for the class of a model runs in a session, and stays after it."""
    calls = []

    def reduce_by_program(model: Net) -> Any:
        """Note the call, and give the parts of the object."""
        calls.append(model)
        return model.__reduce_ex__(4)

    copyreg.pickle(Net, reduce_by_program)
    try:
        problems = judge_copy(0)
        if not calls:
            problems.append("the function of the program did not run")
        if copyreg.dispatch_table.get(Net) is not reduce_by_program:
            problems.append("the session did not give back the function of the program")
    finally:
        del copyreg.dispatch_table[Net]
    if judge_copy(0) or Net in copyreg.dispatch_table:
        problems.append("the session left a function in copyreg")
    return problems


def run_doubled(model: Net, source: torch.Tensor) -> torch.Tensor:
    """Two times the forward of the class of the model: a forward that a program puts on one model."""
    return Net.forward(model, source) * 2.0


def judge_saved(write: Callable[[nn.Module, io.BytesIO], None], read: Callable[[io.BytesIO], nn.Module],
                is_patched: bool = False) -> list[str]:
    """Write a wrapped model, load it, give it other weights, and compare it.  Each one but a patched one has a plan."""
    model, twin = Net(1), Net(1)
    halve(twin)
    if is_patched:
        for net in (model, twin):
            net.forward = functools.partial(run_doubled, net)
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        for call in range(WARM_CALLS):
            model(INPUTS[call])
            ctx.flush()
        problems = [] if is_patched else find_missing_plan(ctx)
        data = io.BytesIO()
        write(model, data)
        data.seek(0)
        loaded = read(data)
        halve(loaded)
        if not is_right(ctx, loaded(INPUTS[0]), twin, INPUTS[0]):
            problems.append("the loaded model gives a wrong result")
        return problems


def replicate_halved(model: Net) -> nn.Module:
    """A replica of the model, as nn.DataParallel makes one for a device, with other weights: the half of each."""
    replica = model._replicate_for_data_parallel()
    for name, child in model._modules.items():
        replica._modules[name] = child._replicate_for_data_parallel()
        for weight, value in child._parameters.items():
            setattr(replica._modules[name], weight, value.detach() * 0.5)
    return replica


def call_replica(model: Net, source: torch.Tensor) -> torch.Tensor:
    """Run a replica of the model that has the half of each weight."""
    return replicate_halved(model)(source)


def call_functional(model: Net, source: torch.Tensor) -> torch.Tensor:
    """Run the model itself with the half of each weight, for this call alone."""
    return functional_call(model, {name: weight.detach() * 0.5 for name, weight in model.named_parameters()}, (source,))


def judge_swapped(call_halved: Callable[[Net, torch.Tensor], torch.Tensor], is_attached: bool = False,
                  is_patched: bool = False) -> list[str]:
    """Call a model with its weights and with other weights in turns, and compare each result.

    The right result is the one of the same call of a twin that no session
    knows.  A patched model has a forward of the program before the session.  A
    replica of it gets this forward, which holds the original, so PyTorch gives
    the result of the weights of the original there.
    """
    model, twin = Net(1), Net(1)
    if is_patched:
        for net in (model, twin):
            net.forward = functools.partial(run_doubled, net)
    swapped_twin = functools.partial(call_halved, twin)
    problems = []
    if not is_patched and torch.equal(swapped_twin(INPUTS[0]), twin(INPUTS[0])):
        problems.append("the call runs with the weights of the model, not with other ones")
    with attach(model) if is_attached else CrucibleNative() as ctx, torch.no_grad():
        if not is_attached:
            ctx.enable_region_replay(model)
        for call in range(WARM_CALLS):
            model(INPUTS[call])
            ctx.flush()
        for source in INPUTS[WARM_CALLS:2 * WARM_CALLS]:
            for name, call_model, right in (("other", call_halved, swapped_twin), ("own", Net.__call__, twin)):
                if not is_right(ctx, call_model(model, source), right, source):
                    problems.append(f"a call with the {name} weights gives a wrong result")
    return problems


def judge_threads(seeds: tuple[int, int], is_grad: bool = False) -> list[str]:
    """Call the models of the seeds in one session, the first one on its thread and the second one on another."""
    models = {seed: Net(seed) for seed in seeds}
    expected = {seed: [Net(seed)(source).detach() for source in INPUTS] for seed in models}
    results: tuple[list[Any], list[Any]] = ([], [])
    start = threading.Barrier(len(seeds))

    def call_model(place: int) -> None:
        """Call the model of a place on each input, and keep each result or error."""
        start.wait()
        with torch.set_grad_enabled(is_grad):
            for source in INPUTS:
                try:
                    results[place].append(models[seeds[place]](source).detach())
                except RuntimeError as error:
                    results[place].append(error)

    with CrucibleNative() as ctx, torch.no_grad():
        for model in models.values():
            ctx.enable_region_replay(model)
        for call in range(WARM_CALLS):
            models[seeds[0]](INPUTS[call])
            ctx.flush()
        other = threading.Thread(target=call_model, args=(1,))
        other.start()
        call_model(0)
        other.join()
        replays = ctx.replay_outcomes[ReplayOutcome.DONE]
    problems = []
    for place, seed in enumerate(seeds):
        for result, right in zip(results[place], expected[seed], strict=True):
            if isinstance(result, RuntimeError):
                problems.append(f"thread {place} raises {type(result).__name__}: {result}")
            elif not torch.equal(result, right):
                problems.append(f"thread {place} gets a wrong result")
    if not is_grad and replays < CALLS // 2:
        problems.append(f"the thread of the session replays {replays} calls")
    return problems


def count_region(call_elsewhere: Callable[[nn.Module, CrucibleNative], None] | None) -> tuple[int, ...]:
    """Run the warm calls of a session, each after a run of call_elsewhere on a second thread, and count the session.

    The counts are the content hash of the region, the iterations that the
    Vigil replayed, the divergences, and whether at least half of the calls got
    a replay.  The number of the replays is no count of the test: the background
    can take the exit of a forward one forward later (note_exit).
    """
    model = Net(1)
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        for source in INPUTS[:WARM_CALLS]:
            if call_elsewhere is not None:
                other = threading.Thread(target=call_elsewhere, args=(model, ctx))
                other.start()
                other.join()
            model(source)
            ctx.flush()
        status = ctx.status()
        return (status.active_content_hash, status.compiled_iterations, status.diverged_count,
                ctx.replay_outcomes[ReplayOutcome.DONE] >= WARM_CALLS // 2)


def judge_marks_of_second_thread() -> list[str]:
    """Call the model on a second thread between the calls of the session, and compare the region with a session alone."""
    statuses = []

    def call_elsewhere(model: nn.Module, ctx: CrucibleNative) -> None:
        """Call the model under no_grad, with a keyword and in grad mode, and give each mark of a forward."""
        with torch.no_grad():
            model(INPUTS[0])
            model(source=INPUTS[0])
        model(INPUTS[0])
        mark_forward = ctx._dispatch.replay_module().mark_forward
        statuses.extend(mark_forward(ctx._handle, mark) for mark in ForwardMark)

    alone = count_region(None)
    beside = count_region(call_elsewhere)
    problems = []
    if not alone[-1]:
        problems.append(f"the session alone replays less than half of its calls: {alone}")
    if beside != alone:
        problems.append(f"the calls of the second thread change the counts of the session from {alone} to {beside}")
    if statuses != [HandleStatus.WRONG_THREAD] * (len(ForwardMark) * WARM_CALLS):
        problems.append(f"the library takes a mark of the second thread: {set(statuses)}")
    return problems


def judge_words_of_a_mark() -> list[str]:
    """Give mark_forward words that it cannot read, and look for the error of the first one.

    CPython permits no read of a number while an error is set.  A second read
    after the error of the first one would put its own error in the place of it.
    """
    too_large = 1 << 70
    problems = []
    with CrucibleNative() as ctx:
        mark_forward = ctx._dispatch.replay_module().mark_forward
        calls: dict[type[Exception], list[tuple[Any, ...]]] = {
            TypeError: [("text", too_large), (ctx._handle, "text"), (ctx._handle,)],
            OverflowError: [(too_large, "text"), (ctx._handle, too_large)],
        }
        for expected, words in calls.items():
            for word in words:
                try:
                    status = mark_forward(*word)
                except (TypeError, OverflowError, SystemError) as error:
                    if type(error) is not expected:
                        problems.append(f"the words {word} give {type(error).__name__}, not {expected.__name__}")
                else:
                    problems.append(f"the words {word} give the status {status}")
        if mark_forward(ctx._handle, ForwardMark.ENTRY) != HandleStatus.LIVE:
            problems.append("a mark after the errors is no live one")
    return problems


def judge_second_session() -> list[str]:
    """Attach a model on a second thread while a session lives, which the library refuses, and compare both models."""
    models, twins = (Net(1), Net(2)), (Net(1), Net(2))
    names = set(vars(twins[1]))
    refusals = []

    def attach_second() -> None:
        """Attach the second model, and keep the refusal."""
        try:
            with attach(models[1]):
                pass
        except CrucibleWrongThreadError as error:
            refusals.append(error)

    problems = []
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(models[0])
        for source in INPUTS[:WARM_CALLS]:
            other = threading.Thread(target=attach_second)
            other.start()
            result = models[0](source)
            other.join()
            ctx.flush()
            if not is_right(ctx, result, twins[0], source):
                problems.append("the model of the session gives a wrong result")
            if not is_right(ctx, models[1](source), twins[1], source):
                problems.append("the refused model gives a wrong result")
    if len(refusals) != WARM_CALLS:
        problems.append(f"the library refuses {len(refusals)} of {WARM_CALLS} sessions on the second thread")
    if set(vars(models[1])) != names or Net in copyreg.dispatch_table:
        problems.append("a refused session left an entry on the model or in copyreg")
    return problems


def judge_order_of_ends() -> list[str]:
    """End two session forwards of one model in the order in which they began."""
    model, twin = Net(1), Net(1)
    names = set(vars(model))
    outside = model.forward
    first = SessionForward(model)
    first.install(model, lambda *args: outside(*args))
    between = model.forward
    second = SessionForward(model)
    second.install(model, lambda *args: between(*args))
    first.remove()
    copied = copy.deepcopy(model)
    problems = [] if set(vars(copied)) == names else [f"a copy holds {sorted(set(vars(copied)) - names)}"]
    second.remove()
    if set(vars(model)) != names:
        problems.append(f"the model holds {sorted(set(vars(model)) - names)}")
    if not torch.equal(model(INPUTS[0]), twin(INPUTS[0])):
        problems.append("the model gives a wrong result")
    return problems


def judge_nested(make: Callable[[], nn.Module], parts: Callable[[nn.Module], tuple[nn.Module, ...]]) -> list[str]:
    """Wrap the parts of a model, call the model, and compare each result."""
    model, twin = make(), make()
    with CrucibleNative() as ctx, torch.no_grad():
        for part in parts(model):
            ctx.enable_region_replay(part)
        for call in range(WARM_CALLS):
            result = model(INPUTS[call])
            ctx.flush()
            if not is_right(ctx, result, twin, INPUTS[call]):
                return ["a call gives a wrong result"]
    return []


def judge_restored() -> list[str]:
    """Return a line for each model that does not get back the forward that it had before the session."""
    patched = Net(1)
    patched.forward = functools.partial(run_doubled, patched)
    before = patched.forward
    plain, attached = Net(2), Net(3)
    names = {name: set(vars(model)) for name, model in (("plain", plain), ("attached", attached), ("patched", patched))}
    with attach(attached) as ctx, torch.no_grad():
        for model in (plain, attached, patched, plain):
            ctx.enable_region_replay(model)
    with attach(patched):
        pass
    problems = [] if patched.__dict__.get("forward") is before else ["the patched model lost its forward"]
    for name, model in (("plain", plain), ("attached", attached), ("patched", patched)):
        if set(vars(model)) != names[name]:
            problems.append(f"the {name} model holds {sorted(set(vars(model)) ^ names[name])}")
    return problems


def write_pickle(model: nn.Module, data: io.BytesIO) -> None:
    """Write the model with pickle."""
    pickle.dump(model, data)


CASES: dict[str, Callable[[], list[str]]] = {
    "blocks of 20 calls": lambda: judge_order(lambda call: call // 20 % 2 == 1),
    "turns": lambda: judge_order(lambda call: call % 2 == 1),
    "second model one time": lambda: judge_order(lambda call: call == 61),
    "refused beside a replay": lambda: judge_order(lambda call: call // 20 % 2 == 1, DrawingNet),
    "copy before a plan": lambda: judge_copy(0),
    "copy with a plan": lambda: judge_copy(WARM_CALLS),
    "copy of a copy": lambda: judge_copy(WARM_CALLS, copies=2),
    "copy of an attached model": lambda: judge_copy(0, is_attached=True),
    "copy of an attached model with a plan": lambda: judge_copy(WARM_CALLS, is_attached=True),
    "copy of a patched model": lambda: judge_copy(WARM_CALLS, is_patched=True),
    "copy of an attached patched model": lambda: judge_copy(0, is_attached=True, is_patched=True),
    "copy of a model that copies itself": lambda: judge_copy(WARM_CALLS, make=SelfCopyingNet),
    "copy of a model around a wrapped model": judge_outer_copy,
    "shallow copy with a plan": lambda: judge_shallow(is_attached=False),
    "shallow copy of an attached model": lambda: judge_shallow(is_attached=True),
    "function of the program in copyreg": judge_reducer,
    "pickle": lambda: judge_saved(write_pickle, pickle.load),
    "pickle of a patched model": lambda: judge_saved(write_pickle, pickle.load, is_patched=True),
    "torch.save": lambda: judge_saved(torch.save, functools.partial(torch.load, weights_only=False)),
    "weights of functional_call": lambda: judge_swapped(call_functional),
    "replica of a model": lambda: judge_swapped(call_replica),
    "replica of an attached model": lambda: judge_swapped(call_replica, is_attached=True),
    "weights of functional_call for a patched model": lambda: judge_swapped(call_functional, is_patched=True),
    "replica of a patched model": lambda: judge_swapped(call_replica, is_patched=True),
    "one model on two threads": lambda: judge_threads((1, 1)),
    "two models on two threads": lambda: judge_threads((1, 2)),
    "two threads with grad mode": lambda: judge_threads((1, 1), is_grad=True),
    "marks of a second thread": judge_marks_of_second_thread,
    "words of a mark": judge_words_of_a_mark,
    "session on a second thread": judge_second_session,
    "sessions that end in the order of their start": judge_order_of_ends,
    "recursion": lambda: judge_nested(lambda: RecursiveNet(1), lambda model: (model,)),
    "model in a model": lambda: judge_nested(lambda: OuterNet(Net(1)), lambda model: (model.inner, model)),
    "restored forwards": judge_restored,
}


def main(names: list[str]) -> int:
    """Run the named cases, or each case, and return 0 when no case has a problem."""
    torch.set_num_threads(1)
    has_problem = False
    chosen = {name: judge for name, judge in CASES.items() if not names or name in names}
    for name, judge in chosen.items():
        try:
            problems = judge()
        except (RuntimeError, pickle.PicklingError, AttributeError) as error:
            problems = [f"raises {type(error).__name__}: {error}"]
        for problem in dict.fromkeys(problems):
            has_problem = True
            print(f"  FAIL: {name}: {problem}", flush=True)
    if not has_problem:
        print(f"test_wrapped_models: each of the {len(chosen)} cases passed", flush=True)
    return int(has_problem)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

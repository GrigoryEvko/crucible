#!/usr/bin/env python3
"""Each wrapped model has a plan of its own, and the plan ends with the model.

The plan is an object of the replay module that the forward of the model owns,
and the garbage collector of Python sees what it holds (PlanObject of
replay_module.cpp).

    turns      models of different depths take turns, each one replays, and
               each result is the one of a twin that no session knows.  More
               models than the cache of the Vigil holds regions get a plan too.
               A model whose region left the cache replays, because its plan
               holds copies.  A write to one model stops no replay of another
    programs   two programs with the same ops in the same order, which read
               their tensors in two ways, give each result right and each
               replay, in one model that switches between them and in two models
    places     two arguments change places between the calls, and an attribute
               switches the end of the forward.  The region of such a call then
               changes after the ops that read the arguments, so the Vigil holds
               their addresses of the recording.  No plan binds one of these
    dropped    a model that the program drops goes at the next collection, with
               its weights and its plan: with a plan and with none, refused,
               attached, and in a cycle of the program
    after      600 models one after the other in one session each replay, and no
               result is the one of an earlier model
    fill       a session that records the fill of the weights replays that loop,
               and the first forward of a model ends it with no divergence
    numerics   a change of the numerics between the calls of two models, whose
               first ops are equal, gives no wrong result and no wrong plan
    running    the kernel of a replay runs Python code that drops the model,
               ends its wrap, or collects the garbage, also on another thread.
               The replay gives the right result, and the plan goes after it
    threads    a collection on another thread ends the watch there, and the
               thread of the session drops the plan at its next prepare, or at
               the end of the session
    ended      disable_region_replay ends the plan at once, and a kept forward
               of the session runs eagerly
    full       a session wraps 255 models, and the process holds 256 plans.  A
               model past each limit is refused, with its reason and no record,
               and a wrap after the end of another one gets its place
"""

from __future__ import annotations

import gc
import random
import sys
import threading
import weakref
from collections.abc import Callable
from pathlib import Path
from typing import Any

import torch
from torch import nn
from torch.nn import functional

sys.path.insert(0, str(Path(__file__).resolve().parent))

from case_runner import run_cases
from crucible_native import MOST_WRAPPED_MODELS, CrucibleNative, ReplayOutcome, attach

WIDTH = 8
WARM_CALLS = 24
CALLS = 48
# The calls of one turn of a program of judge_programs, whose inputs are INPUTS two times.
TURN_CALLS = 12
# The most plans of a process (kPlanPlaces of replay_api.h).
PLACES = 256
# The calls of judge_places.
PLACE_CALLS = 400
# The models that a session wraps one after the other, and the calls of each one.
SERIAL_MODELS = 600
SERIAL_CALLS = 10
# The most layers that judge_fill makes before their fill must replay.
MOST_FILLS = 200
# The changes of the numerics of judge_numerics, and the calls of each model after one.
NUMERICS = ("medium", "highest", "medium", "highest")
NUMERICS_CALLS = 16
# The sessions of judge_repeats, their models, and the most rounds up to the last plan.
REPEATS = 36
REPEAT_MODELS = 17
REPEAT_ROUNDS = 32
INPUTS = [torch.randn(4, WIDTH, generator=torch.Generator().manual_seed(700 + call)) for call in range(CALLS)]


class HookKernel:
    """The kernel of the op hook::call, which gives the negative of its source.

    Its call is a function of C++, so the trace of a verify sees no Python code
    in it, and a model with the op gets a plan.  set_hook puts Python code in
    its place for one call.
    """

    __call__ = staticmethod(torch.neg)

    @classmethod
    def set_hook(cls, act: Callable[[], None]) -> None:
        """Let the next call run act first."""

        def run(source: torch.Tensor) -> torch.Tensor:
            """Put the function of C++ back, run act, and give the negative of the source."""
            cls.end_hook()
            act()
            return torch.neg(source)

        cls.__call__ = staticmethod(run)

    @classmethod
    def end_hook(cls) -> None:
        """Put the function of C++ back."""
        cls.__call__ = staticmethod(torch.neg)


LIBRARY = torch.library.Library("hook", "DEF")
LIBRARY.define("call(Tensor source) -> Tensor")
LIBRARY.impl("call", HookKernel(), "CPU")


class Net(nn.Module):
    """Some linear layers with a relu after each one but the last."""

    def __init__(self, seed: int, depth: int = 2) -> None:
        """Make the layers from the seed."""
        super().__init__()
        torch.manual_seed(seed)
        self.layers = nn.ModuleList(nn.Linear(WIDTH, WIDTH) for _ in range(depth))

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Run the layers."""
        for layer in self.layers[:-1]:
            source = functional.relu(layer(source))
        return self.layers[-1](source)


class HookedNet(Net):
    """A net that runs the op with the hook between its layers."""

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Run the first layer, the op and the last layer."""
        return self.layers[1](torch.ops.hook.call(self.layers[0](source)))


class RefusedNet(Net):
    """A net that a replay refuses, because its forward writes a number."""

    calls = 0

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Count the call, and run the layers."""
        self.calls += 1
        return super().forward(source)


class SwitchNet(nn.Module):
    """A net that runs one of two programs with the same ops in the same order, which read their tensors in two ways."""

    def __init__(self, programs: tuple[Callable[..., torch.Tensor], Callable[..., torch.Tensor]], which: int) -> None:
        """Keep the two programs, the place of the one that runs, and two buffers."""
        super().__init__()
        self.programs = programs
        self.which = which
        self.register_buffer("low", torch.linspace(0.5, 1.5, WIDTH))
        self.register_buffer("high", torch.linspace(2.0, 3.0, WIDTH))

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Run the program."""
        return self.programs[self.which](self, source)


def scale_by_std(_net: SwitchNet, source: torch.Tensor) -> torch.Tensor:
    """Subtract the mean of each row, and divide by its deviation."""
    std, mean = torch.std_mean(source, -1, keepdim=True)
    return (source - mean) / std


def scale_by_mean(_net: SwitchNet, source: torch.Tensor) -> torch.Tensor:
    """Subtract the deviation of each row, and divide by its mean."""
    std, mean = torch.std_mean(source, -1, keepdim=True)
    return (source - std) / mean


def read_one_buffer(net: SwitchNet, source: torch.Tensor) -> torch.Tensor:
    """Read one buffer two times."""
    return functional.relu(source).sub(net.low).mul(net.low)


def read_two_buffers(net: SwitchNet, source: torch.Tensor) -> torch.Tensor:
    """Read two buffers one time each."""
    return functional.relu(source).sub(net.low).mul(net.high)


def watch_memory(model: Net) -> weakref.ref[Any]:
    """Put a weight on the memory of an array into the model, and give a weak reference to the array.

    A weak reference to a parameter dies with the collection, also when a plan
    of the library still holds its tensor.  The array goes only when the storage
    of the weight goes.
    """
    array = model.layers[0].weight.detach().numpy().copy()
    model.layers[0].weight = nn.Parameter(torch.from_numpy(array))
    return weakref.ref(array)


def count_plans(ctx: CrucibleNative) -> int:
    """The plans of the process."""
    return ctx.replay_counts()["plans"]


def warm(ctx: CrucibleNative, model: nn.Module, calls: int = WARM_CALLS) -> None:
    """Call the model until it can replay."""
    for source in INPUTS[:calls]:
        model(source)
        ctx.flush()


def judge_turns(depths: tuple[int, ...]) -> list[str]:
    """Call some models in turns, compare each result, and count the replays of the second half."""
    models, twins = [Net(seed, depth) for seed, depth in enumerate(depths)], [
        Net(seed, depth) for seed, depth in enumerate(depths)]
    problems = []
    with CrucibleNative() as ctx, torch.no_grad():
        for model in models:
            ctx.enable_region_replay(model)
        for call, source in enumerate(INPUTS):
            if call == CALLS // 2:
                replays = ctx.replay_outcomes[ReplayOutcome.DONE]
            for model, twin in zip(models, twins, strict=True):
                result = model(source)
                result.argmax(-1)
                ctx.flush()
                if not torch.equal(result, twin(source)):
                    problems.append("a call gives a wrong result")
        replays = ctx.replay_outcomes[ReplayOutcome.DONE] - replays
        if count_plans(ctx) != len(models):
            problems.append(f"{count_plans(ctx)} plans for {len(models)} models")
        if replays != len(models) * CALLS // 2:
            problems.append(f"{replays} replays in {len(models) * CALLS // 2} calls")
        if ctx.follow_counts["follow_divergences"] != 0:
            problems.append("a follow diverges")
    return problems


def judge_repeats() -> list[str]:
    """Open many sessions with more models in turns than the region cache holds, and look for a model with no plan.

    The background pipeline runs beside the calls, so the sessions differ in
    their timing.  A model that waits for a place in the region cache behind
    models that come no more shows only in a few of them.
    """
    problems = []
    for session in range(REPEATS):
        models = [Net(seed, 2 + seed) for seed in range(REPEAT_MODELS)]
        with CrucibleNative() as ctx, torch.no_grad():
            plans = count_plans(ctx)
            for model in models:
                ctx.enable_region_replay(model)
            for call in range(REPEAT_ROUNDS):
                for model in models:
                    model(INPUTS[call % CALLS])
                    ctx.flush()
                if count_plans(ctx) == plans + REPEAT_MODELS:
                    break
            else:
                problems.append(f"session {session} gives {count_plans(ctx) - plans} plans in {REPEAT_ROUNDS} rounds")
        del models, model
        gc.collect()
    return problems


def judge_write() -> list[str]:
    """Write an attribute of one of two models before each of its calls, and count the replays of the other one."""
    written, other, twins = Net(1), Net(2), (Net(1), Net(2))
    problems = []
    with CrucibleNative() as ctx, torch.no_grad():
        for model in (written, other):
            ctx.enable_region_replay(model)
            warm(ctx, model)
        prepares = ctx.prepare_outcomes[ReplayOutcome.DONE]
        for call, source in enumerate(INPUTS):
            written.call = call
            replays = ctx.replay_outcomes[ReplayOutcome.DONE]
            results = [written(source)]
            if ctx.replay_outcomes[ReplayOutcome.DONE] != replays:
                problems.append("the plan of the written model is not stale")
            results.append(other(source))
            if ctx.replay_outcomes[ReplayOutcome.DONE] != replays + 1:
                problems.append("a write to one model stops a replay of the other one")
            if not all(torch.equal(result, twin(source)) for result, twin in zip(results, twins, strict=True)):
                problems.append("a call gives a wrong result")
            ctx.flush()
        if ctx.prepare_outcomes[ReplayOutcome.DONE] == prepares:
            problems.append("the written model gets no new plan")
    return problems


def judge_readers() -> list[str]:
    """Change what some of 20 models read, call each model, and count the plans that the change made stale."""
    kinds = [HookedNet if seed % 4 == 0 else Net for seed in range(20)]
    models, twins = [kind(seed) for seed, kind in enumerate(kinds)], [kind(seed) for seed, kind in enumerate(kinds)]
    changes: dict[str, tuple[Callable[[], None], int]] = {
        "an attribute of one model": (lambda: setattr(models[7], "mark", 1), 1),
        "an attribute of the class of five models": (lambda: setattr(HookedNet, "mark", 1), 5),
        "a global that no forward reads": (lambda: globals().update(mark=1), 0),
    }
    problems = []
    with CrucibleNative() as ctx, torch.no_grad():
        for model in models:
            ctx.enable_region_replay(model)
            warm(ctx, model)
        try:
            for name, (change, readers) in changes.items():
                before = ctx.replay_counts()["stale_calls"]
                change()
                for model, twin in zip(models, twins, strict=True):
                    if not torch.equal(model(INPUTS[0]), twin(INPUTS[0])):
                        problems.append(f"a call after a change of {name} gives a wrong result")
                    ctx.flush()
                stale = ctx.replay_counts()["stale_calls"] - before
                if stale != readers:
                    problems.append(f"a change of {name} makes {stale} plans stale, not {readers}")
        finally:
            del HookedNet.mark, globals()["mark"]
    return problems


def judge_programs(first: Callable[..., torch.Tensor], second: Callable[..., torch.Tensor]) -> list[str]:
    """Run two programs with the same ops, in one model that switches between them and in two models, and compare each
    result with the one of a twin.

    The guards of the two programs are equal, and their content hashes differ.
    So each program gets a region of its own, and each one replays in its last
    turn.  No replay of a program comes from the region of the other one, so no
    follow differs.  Two models have a region each, so no forward diverges.
    """
    problems = []
    for is_one_model in (True, False):
        kind = "one model" if is_one_model else "two models"
        models = [SwitchNet((first, second), which) for which in (0, 1)]
        twins = [SwitchNet((first, second), which) for which in (0, 1)]
        replays = [0, 0]
        with CrucibleNative() as ctx, torch.no_grad():
            for model in models[:1] if is_one_model else models:
                ctx.enable_region_replay(model)
            for call, source in enumerate(INPUTS + INPUTS):
                which = call // TURN_CALLS % 2
                if call % TURN_CALLS == 0:
                    replays[which] = -ctx.replay_outcomes[ReplayOutcome.DONE]
                model = models[0] if is_one_model else models[which]
                if model.which != which:
                    model.which = which
                if not torch.equal(model(source), twins[which](source)):
                    problems.append(f"call {call} gives a wrong result with {kind}")
                ctx.flush()
                if call % TURN_CALLS == TURN_CALLS - 1:
                    replays[which] += ctx.replay_outcomes[ReplayOutcome.DONE]
            if 0 in replays:
                problems.append(f"the programs replay {replays} calls of their last turn with {kind}")
            if ctx.follow_counts["follow_divergences"] != 0:
                problems.append(f"{ctx.follow_counts['follow_divergences']} follows differ with {kind}")
            if not is_one_model and ctx.diverged_count() != 0:
                problems.append(f"{ctx.diverged_count()} forwards diverge with {kind}")
    return problems


class SwitchedNet(nn.Module):
    """A net that reads two arguments, and whose end depends on a number."""

    which = 0

    def forward(self, first: torch.Tensor, second: torch.Tensor) -> torch.Tensor:
        """Mix the arguments, and run the function of the number."""
        mixed = first * 2.0 - second * 3.0
        return torch.tanh(mixed) if self.which else functional.relu(mixed)


def judge_places() -> list[str]:
    """Give two tensors in each order while the end of the forward switches, and count the follows that differ.

    A plan with the arguments in the wrong places gives another result.  The
    first follow of the plan finds that, so the calls stay right and the count
    tells of it.
    """
    model, pair, draw, wrong, switches = SwitchedNet(), INPUTS[:2], random.Random(3), 0, 0
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        for _ in range(PLACE_CALLS):
            if draw.random() < 0.15:
                model.which = 1 - model.which
            arguments, before = draw.sample(pair, 2), ctx.diverged_count()
            result = model(*arguments)
            with ctx.unrecorded():
                wrong += not torch.equal(result, SwitchedNet.forward(model, *arguments))
            ctx.flush()
            switches += ctx.diverged_count() > before
        replays, divergences = ctx.replay_outcomes[ReplayOutcome.DONE], ctx.follow_counts["follow_divergences"]
    problems = [f"{wrong} calls give a wrong result"] if wrong else []
    problems += [f"{divergences} follows differ"] if divergences else []
    return problems + ([] if replays and switches else [f"{replays} calls replay, and {switches} switch the region"])


def judge_left_region() -> list[str]:
    """Replay a model after ten other models filled the cache of the Vigil with their regions."""
    model, twin = Net(1, 2), Net(1, 2)
    others = [Net(seed, 3 + seed) for seed in range(10)]
    problems = []
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        warm(ctx, model)
        for other in others:
            ctx.enable_region_replay(other)
            warm(ctx, other)
        replays = ctx.replay_outcomes[ReplayOutcome.DONE]
        for source in INPUTS:
            if not torch.equal(model(source), twin(source)):
                problems.append("a call gives a wrong result")
        if ctx.replay_outcomes[ReplayOutcome.DONE] - replays < CALLS - 2:
            problems.append("the model does not replay after its region left the cache")
    return problems


def judge_dropped(make: Callable[[], nn.Module], calls: int = WARM_CALLS, has_cycle: bool = False,
                  is_attached: bool = False, is_wrapped: bool = True) -> list[str]:
    """Drop a model, collect the garbage, and look for the model, a weight and the plan."""
    model = make()
    if has_cycle:
        model.__dict__["owner"] = {"model": model}
    held, weight = weakref.ref(model), watch_memory(model)
    problems = []
    session = attach(model) if is_attached else CrucibleNative()
    with session as ctx, torch.no_grad():
        plans = count_plans(ctx)
        if is_wrapped:
            ctx.enable_region_replay(model)
        warm(ctx, model, calls)
        has_plan = count_plans(ctx) > plans
        if has_plan != (is_wrapped and calls == WARM_CALLS and not isinstance(model, RefusedNet)):
            problems.append(f"the model {'has' if has_plan else 'has no'} plan before the drop")
        del model
        gc.collect()
        if held() is not None:
            problems.append("the model lives after the collection")
        if weight() is not None:
            problems.append("the memory of a weight lives after the collection")
        if count_plans(ctx) != plans:
            problems.append("the plan lives after the collection")
        # The session goes on with another model.
        other, twin = Net(5), Net(5)
        ctx.enable_region_replay(other)
        for source in INPUTS:
            if not torch.equal(other(source), twin(source)):
                problems.append("a later model gives a wrong result")
            ctx.flush()
    return problems


def judge_running(act: Callable[[CrucibleNative, list[nn.Module]], None], ends_plan: bool) -> list[str]:
    """Run act in a kernel of a replay, compare the result, and look for the plan after it."""
    models, twin = [HookedNet(1)], HookedNet(1)
    problems = []
    with CrucibleNative() as ctx, torch.no_grad():
        plans = count_plans(ctx)
        ctx.enable_region_replay(models[0])
        warm(ctx, models[0])
        right = twin(INPUTS[0])
        forward = models[0].forward
        replays = ctx.replay_outcomes[ReplayOutcome.DONE]
        runs = []

        def hook() -> None:
            """Run act, and note it."""
            runs.append(True)
            act(ctx, models)

        HookKernel.set_hook(hook)
        result = forward(INPUTS[0])
        HookKernel.end_hook()
        if not runs or ctx.replay_outcomes[ReplayOutcome.DONE] != replays + 1:
            problems.append("the act does not run in a replay")
        if not torch.equal(result, right):
            problems.append("the replay gives a wrong result")
        del forward
        gc.collect()
        if (count_plans(ctx) == plans) != ends_plan:
            problems.append(f"the plan {'lives' if ends_plan else 'is gone'} after the replay")
        if not torch.equal(HookedNet(1)(INPUTS[1]), twin(INPUTS[1])):
            problems.append("a later forward gives a wrong result")
    return problems


def drop_model(_ctx: CrucibleNative, models: list[nn.Module]) -> None:
    """Drop the model, and collect the garbage."""
    models.clear()
    gc.collect()


def end_wrap(ctx: CrucibleNative, models: list[nn.Module]) -> None:
    """End the replay of the model."""
    ctx.disable_region_replay(models[0])


def call_and_end_wrap(ctx: CrucibleNative, models: list[nn.Module]) -> None:
    """Call the model inside its own replay, and then end its replay."""
    result = models[0](INPUTS[1])
    if not torch.equal(result, HookedNet(1)(INPUTS[1])):
        raise AssertionError("a call of the model inside its replay gives a wrong result")
    ctx.disable_region_replay(models[0])


def collect_elsewhere(_ctx: CrucibleNative, _models: list[nn.Module]) -> None:
    """Collect the garbage on another thread."""
    thread = threading.Thread(target=gc.collect)
    thread.start()
    thread.join()


def judge_one_after_the_other() -> list[str]:
    """Wrap, call and drop many more models than a session has numbers, and look at each result and each replay.

    The program collects no garbage itself.  Two models in a row have other
    weights, and half of them have another depth.  So an output, a plan or a
    region of an old model shows as a wrong result or as a missing replay.
    """
    problems = []
    first_divergence = ""
    with CrucibleNative() as ctx, torch.no_grad():
        plans = count_plans(ctx)
        for seed in range(SERIAL_MODELS):
            model, twin = Net(seed, 2 + seed % 2), Net(seed, 2 + seed % 2)
            ctx.enable_region_replay(model)
            replays = ctx.replay_outcomes[ReplayOutcome.DONE]
            for call, source in enumerate(INPUTS[:SERIAL_CALLS]):
                if not torch.equal(model(source), twin(source)):
                    problems.append(f"model {seed} gives a wrong result")
                if not first_divergence and ctx.diverged_count() != 0:
                    first_divergence = (f"the first time in call {call} of model {seed} with {2 + seed % 2} layers, and the "
                                        f"last region has {ctx.active_num_ops()} ops")
                # Half of the models end with their last ops still in the ring.
                if seed % 4 < 2 or call < SERIAL_CALLS - 1:
                    ctx.flush()
            if ctx.replay_outcomes[ReplayOutcome.DONE] == replays:
                problems.append(f"model {seed} does not replay")
            del model
        gc.collect()
        if count_plans(ctx) != plans or ctx.follow_counts["follow_divergences"] != 0:
            problems.append(f"{count_plans(ctx) - plans} plans live after their models, and "
                            f"{ctx.follow_counts['follow_divergences']} follows diverge")
        if ctx.diverged_count() != 0:
            problems.append(f"the Vigil diverges {ctx.diverged_count()} times, {first_divergence}")
    return problems


def judge_fill() -> list[str]:
    """Make layers in the session until the loop of their fill replays, then call a model of the first two of them."""
    problems = []
    with CrucibleNative() as ctx, torch.no_grad():
        layers = [nn.Linear(WIDTH, WIDTH), nn.Linear(WIDTH, WIDTH)]
        while not ctx.is_compiled() and len(layers) < MOST_FILLS:
            layers.append(nn.Linear(WIDTH, WIDTH))
            ctx.flush()
        if not ctx.is_compiled():
            problems.append(f"the fill of {MOST_FILLS} layers does not replay, so the case proves nothing")
        model = nn.Sequential(layers[0], nn.ReLU(), layers[1])
        ctx.enable_region_replay(model)
        for source in INPUTS:
            result = model(source)
            with ctx.unrecorded():
                if not torch.equal(result, layers[1](torch.relu(layers[0](source)))):
                    problems.append("a call gives a wrong result")
            ctx.flush()
        if ctx.diverged_count() != 0 or ctx.replay_outcomes[ReplayOutcome.DONE] == 0:
            problems.append(f"the Vigil diverges {ctx.diverged_count()} times in "
                            f"{ctx.replay_outcomes[ReplayOutcome.DONE]} replays")
    return problems


def judge_numerics() -> list[str]:
    """Change the numerics between the calls of two models that start with the same ops, and compare each result.

    The Vigil refuses each region of the numerics before, so no model has a
    region to start, and the region of the other model has the same first ops.
    The background is late for half of the calls.
    """
    models, twins = [Net(1, 2), Net(2, 3)], [Net(1, 2), Net(2, 3)]
    problems = []
    before = torch.get_float32_matmul_precision()
    with CrucibleNative() as ctx, torch.no_grad():
        plans = count_plans(ctx)
        for model in models:
            ctx.enable_region_replay(model)
        try:
            for change, precision in enumerate((before, *NUMERICS)):
                torch.set_float32_matmul_precision(precision)
                replays = ctx.replay_outcomes[ReplayOutcome.DONE]
                for call, source in enumerate(INPUTS[:NUMERICS_CALLS]):
                    for model, twin in zip(models, twins, strict=True):
                        if not torch.equal(model(source), twin(source)):
                            problems.append(f"a call after change {change} gives a wrong result")
                        if call % 2 == 0:
                            ctx.flush()
                if count_plans(ctx) != plans + 2 or ctx.replay_outcomes[ReplayOutcome.DONE] == replays:
                    problems.append(f"{count_plans(ctx) - plans} plans and "
                                    f"{ctx.replay_outcomes[ReplayOutcome.DONE] - replays} replays after change {change}")
                if ctx.follow_counts["follow_divergences"] != 0 or ctx.diverged_count() > change:
                    problems.append(f"{ctx.follow_counts['follow_divergences']} follows and {ctx.diverged_count()} regions "
                                    f"diverge after change {change}")
        finally:
            torch.set_float32_matmul_precision(before)
    return problems


def judge_other_thread(has_later_model: bool) -> list[str]:
    """Drop a model, collect it on another thread, and prepare a plan of another model, or end the session."""
    model, other, twin = Net(1), Net(2), Net(2)
    held, weight = weakref.ref(model), watch_memory(model)
    problems = []
    with CrucibleNative() as ctx, torch.no_grad():
        plans = count_plans(ctx)
        ctx.enable_region_replay(model)
        warm(ctx, model)
        gc.disable()
        try:
            del model
            collect_elsewhere(ctx, [])
        finally:
            gc.enable()
        if held() is not None:
            problems.append("the model lives after the collection")
        if count_plans(ctx) != plans + 1 or weight() is None:
            problems.append("another thread drops the plan of the library")
        if has_later_model:
            ctx.enable_region_replay(other)
            for source in INPUTS:
                if not torch.equal(other(source), twin(source)):
                    problems.append("a later model gives a wrong result")
                ctx.flush()
            gc.collect()
            if count_plans(ctx) != plans + 1:
                problems.append("the thread of the session keeps the place of the dropped model")
    if weight() is not None or count_plans(ctx) != plans:
        problems.append("the thread of the session keeps the plan of the dropped model")
    return problems


def judge_ended() -> list[str]:
    """End the replay of one of two models, and call both, one also through a kept forward."""
    models, twins = [Net(1), Net(2)], [Net(1), Net(2)]
    names = set(vars(twins[0]))
    problems = []
    with CrucibleNative() as ctx, torch.no_grad():
        plans = count_plans(ctx)
        for model in models:
            ctx.enable_region_replay(model)
            warm(ctx, model)
        kept = models[0].forward
        ctx.disable_region_replay(models[0])
        ctx.disable_region_replay(models[0])
        if count_plans(ctx) != plans + 1 or set(vars(models[0])) != names:
            problems.append("the end of the wrap leaves a plan or an entry")
        for source in INPUTS:
            replays = ctx.replay_outcomes[ReplayOutcome.DONE]
            results = [models[0](source), kept(source)]
            if ctx.replay_outcomes[ReplayOutcome.DONE] != replays:
                problems.append("a model with no wrap replays")
            if not all(torch.equal(result, twins[0](source)) for result in results):
                problems.append("a model with no wrap gives a wrong result")
            if not torch.equal(models[1](source), twins[1](source)):
                problems.append("the other model gives a wrong result")
        if ctx.replay_outcomes[ReplayOutcome.DONE] < CALLS:
            problems.append("the end of one wrap stops the replays of the other model")
        ctx.enable_region_replay(models[0])
        warm(ctx, models[0])
        if count_plans(ctx) != plans + 2:
            problems.append("a new wrap of the model gets no plan")
    return problems


def judge_past_limit(ctx: CrucibleNative, make: Callable[[], Net], reason: str) -> list[str]:
    """Wrap a model past a limit, and look at its results, its gate of the record and its reason."""
    late, twin = make(), make()
    problems = []
    ctx.enable_region_replay(late)
    for call, source in enumerate(INPUTS):
        if not torch.equal(late(source), twin(source)):
            problems.append("the model past the limit gives a wrong result")
        ctx.flush()
        if call >= WARM_CALLS and torch._C._dispatch_tls_is_dispatch_key_included(ctx._dispatch_key):
            problems.append("the session records the model past the limit")
    if ctx.replay_refusal is None or reason not in ctx.replay_refusal:
        problems.append(f"the refusal is {ctx.replay_refusal!r}")
    return problems


def judge_full() -> list[str]:
    """Wrap one model more than a session has numbers, and one more than the process has plans, and end a wrap."""
    problems = []
    with CrucibleNative() as ctx, torch.no_grad():
        models = [Net(seed) for seed in range(MOST_WRAPPED_MODELS)]
        for model in models:
            ctx.enable_region_replay(model)
            warm(ctx, model, 8)
        if count_plans(ctx) != MOST_WRAPPED_MODELS:
            problems.append(f"{count_plans(ctx)} plans, not {MOST_WRAPPED_MODELS}")
        problems += judge_past_limit(ctx, lambda: Net(999), f"wraps {MOST_WRAPPED_MODELS} other models")

        # The end of a wrap gives its number to the next one.
        ctx.disable_region_replay(models[0])
        late, twin = Net(999), Net(999)
        ctx.enable_region_replay(late)
        warm(ctx, late, 8)
        replays = ctx.replay_outcomes[ReplayOutcome.DONE]
        if not torch.equal(late(INPUTS[0]), twin(INPUTS[0])) or ctx.replay_outcomes[ReplayOutcome.DONE] == replays:
            problems.append("the model gets no plan after the end of another wrap")
        if not torch.equal(models[-1](INPUTS[0]), Net(MOST_WRAPPED_MODELS - 1)(INPUTS[0])):
            problems.append("the last model gives a wrong result")

        # A second session takes the last plans of the process.
        with CrucibleNative() as other:
            for seed in range(PLACES - MOST_WRAPPED_MODELS):
                models.append(Net(2000 + seed))
                other.enable_region_replay(models[-1])
                warm(other, models[-1], 8)
            if count_plans(other) != PLACES:
                problems.append(f"{count_plans(other)} plans, not {PLACES}")
            problems += judge_past_limit(other, lambda: Net(998), f"holds {PLACES} plans")
    return problems


CASES: dict[str, Callable[[], list[str]]] = {
    "two models in turns": lambda: judge_turns((2, 3)),
    "models of one architecture in turns": lambda: judge_turns((2, 2, 2)),
    "9 models in turns": lambda: judge_turns(tuple(range(2, 11))),
    "17 models in turns": lambda: judge_turns(tuple(range(2, 19))),
    "24 models in turns": lambda: judge_turns(tuple(range(2, 26))),
    "17 models in turns, in many sessions": judge_repeats,
    "write to one of two models": judge_write,
    "change that some of 20 models read": judge_readers,
    "two results of one op, read in two orders": lambda: judge_programs(scale_by_std, scale_by_mean),
    "one buffer or two buffers": lambda: judge_programs(read_one_buffer, read_two_buffers),
    "region that left the cache": judge_left_region,
    "arguments that change places": judge_places,
    "dropped with a plan": lambda: judge_dropped(lambda: Net(1)),
    "dropped with no plan": lambda: judge_dropped(lambda: Net(1), calls=1),
    "dropped before a call": lambda: judge_dropped(lambda: Net(1), calls=0),
    "dropped after a refusal": lambda: judge_dropped(lambda: RefusedNet(1)),
    "dropped in a cycle": lambda: judge_dropped(lambda: Net(1), has_cycle=True),
    "dropped after an attach": lambda: judge_dropped(lambda: Net(1), is_attached=True, is_wrapped=False),
    "dropped after an attach and a wrap": lambda: judge_dropped(lambda: Net(1), is_attached=True),
    "model dropped in its replay": lambda: judge_running(drop_model, ends_plan=True),
    "models one after the other": judge_one_after_the_other,
    "fill of the weights before the first forward": judge_fill,
    "numerics that change between two models": judge_numerics,
    "wrap ended in its replay": lambda: judge_running(end_wrap, ends_plan=True),
    "call and end of the wrap in a replay": lambda: judge_running(call_and_end_wrap, ends_plan=True),
    "collection on another thread in a replay": lambda: judge_running(collect_elsewhere, ends_plan=False),
    "collection on another thread": lambda: judge_other_thread(has_later_model=True),
    "collection on another thread before the end of the session": lambda: judge_other_thread(has_later_model=False),
    "end of a wrap": judge_ended,
    "full process": judge_full,
}


def main(names: list[str]) -> int:
    """Run the named cases, or each case (run_cases)."""
    torch.set_num_threads(1)
    return run_cases("test_model_plans", CASES, names)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

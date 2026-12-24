#!/usr/bin/env python3
"""A session records no op that no region can hold, and a replay reads each write of the program to a weight.

The exit of an eager forward closes the gate of the record of the thread, and
the entry of the next one opens it (mark_forward of replay_api.h).  With a
closed gate an op takes the path of a program with no session.

    writes     a write to a weight between two replays, with a closed gate, in
               each way that a program has: an op in place, a load, an average,
               a view, .data, numpy, the storage, another thread and a new
               tensor.  Each later call gives the result of a twin that no
               session knows.  The kernels of a replay read the weight itself,
               a new storage gives BINDING, and a new object gives STALE
    swap       torch.utils.swap_tensors refuses a weight that a plan holds
    replays    the gate is closed between the calls of a loop, also when the
               loop enters inference_mode for each batch, and a body of
               unrecorded() still records nothing
    refused    a refused model runs with a closed gate, and the log says that
               the session finds no new region of it
    unanswered a call with a keyword argument, and one under autocast, run with
               a closed gate, and later plain calls of the model replay
    training   the first iteration of a training loop after an evaluation loop
               is whole, a step of an optimizer keeps the gate open, and a
               refused teacher is a part of the iteration
    attached   a session that attached a model keeps the gate open
    threads    a call and a mark on another thread change no gate
"""

from __future__ import annotations

import logging
import sys
import threading
from collections.abc import Callable
from pathlib import Path
from typing import Any, NamedTuple

import torch
from torch import nn
from torch.nn import functional
from torch.nn.utils import prune

sys.path.insert(0, str(Path(__file__).resolve().parent))

from crucible_native import CrucibleNative, CrucibleWrongThreadError, ReplayOutcome, TlsMode, attach

WIDTH = 8
WARM_CALLS = 24
LATE_CALLS = 24
INPUTS = [torch.randn(4, WIDTH, generator=torch.Generator().manual_seed(500 + call))
          for call in range(WARM_CALLS + LATE_CALLS)]
LABELS = torch.arange(4) % WIDTH


class Net(nn.Module):
    """Two linear layers with a relu between them, and a buffer."""

    def __init__(self, seed: int) -> None:
        """Make the layers from the seed."""
        super().__init__()
        torch.manual_seed(seed)
        self.first = nn.Linear(WIDTH, WIDTH)
        self.last = nn.Linear(WIDTH, WIDTH)
        self.register_buffer("shift", torch.ones(WIDTH))

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Run the layers, and add the buffer."""
        return self.last(functional.relu(self.first(source))) + self.shift


class WatchedNet(Net):
    """A net that a replay refuses, because its forward notes the gate of the record in a list."""

    def __init__(self, seed: int, is_open: Callable[[], bool]) -> None:
        """Make the layers, and keep the function that reads the gate."""
        super().__init__(seed)
        self.is_open = is_open
        self.gates: list[bool] = []

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Note the gate, and run the layers."""
        self.gates.append(self.is_open())
        return super().forward(source)


def is_gate_open(ctx: CrucibleNative) -> bool:
    """True when the ops of this thread reach the session."""
    return torch._C._dispatch_tls_is_dispatch_key_included(ctx._dispatch_key)


OTHER = {name: value.clone() for name, value in Net(7).state_dict().items()}


def average_weights(model: nn.Module) -> None:
    """Move each weight a part of the way to the weights of another net."""
    for name, weight in model.named_parameters():
        weight.lerp_(OTHER[name], 0.3)


def write_through_numpy(model: nn.Module) -> None:
    """Scale the first weight through the array that shares its memory."""
    model.first.weight.detach().numpy()[...] *= 3


def write_through_storage(model: nn.Module) -> None:
    """Copy other bytes into the storage of the first weight."""
    model.first.weight.untyped_storage().copy_(OTHER["first.weight"].clone().untyped_storage())


def assign_data(model: nn.Module) -> None:
    """Give the first weight another storage through .data."""
    model.first.weight.data = OTHER["first.weight"].clone()


def assign_parameter(model: nn.Module) -> None:
    """Put a new parameter into the place of the first weight."""
    model.first.weight = nn.Parameter(OTHER["first.weight"].clone())


def assign_buffer(model: nn.Module) -> None:
    """Put a new tensor into the place of the buffer."""
    model.shift = torch.full((WIDTH,), 5.0)


def write_vector(model: nn.Module) -> None:
    """Give all weights the parts of one long vector."""
    count = sum(weight.numel() for weight in model.parameters())
    nn.utils.vector_to_parameters(torch.arange(count, dtype=torch.float32) / 99, model.parameters())


def on_other_thread(write: Callable[[nn.Module], Any]) -> Callable[[nn.Module], None]:
    """Give a write that runs on another thread, under no_grad there too."""

    def run(model: nn.Module) -> None:
        """Start the thread, and wait for its end."""
        thread = threading.Thread(target=torch.no_grad()(write), args=(model,))
        thread.start()
        thread.join()

    return run


class Write(NamedTuple):
    """One way to write a weight, and whether the next call still replays."""

    run: Callable[[nn.Module], Any]
    has_replay: bool


WRITES = {
    "op in place": Write(lambda model: model.first.weight.mul_(2), True),
    "out argument": Write(lambda model: torch.mul(model.first.weight, 2, out=model.first.weight), True),
    "load of a state dict": Write(lambda model: model.load_state_dict(OTHER), True),
    "load that assigns": Write(lambda model: model.load_state_dict(OTHER, assign=True), False),
    "average of the weights": Write(average_weights, True),
    "foreach op": Write(lambda model: torch._foreach_mul_(list(model.parameters()), 0.5), True),
    "function of nn.init": Write(lambda model: nn.init.constant_(model.first.weight, 0.5), True),
    "view": Write(lambda model: model.last.weight[0].zero_(), True),
    "view of a view": Write(lambda model: model.first.weight.t()[1:3].fill_(2), True),
    "op in place on .data": Write(lambda model: model.first.weight.data.mul_(3), True),
    "op in place on a detached tensor": Write(lambda model: model.first.weight.detach().add_(1), True),
    "assignment of .data": Write(assign_data, False),
    "set_": Write(lambda model: model.first.weight.set_(OTHER["first.weight"].clone()), False),
    "numpy": Write(write_through_numpy, True),
    "storage": Write(write_through_storage, True),
    "vector of all weights": Write(write_vector, False),
    "new parameter": Write(assign_parameter, False),
    "write to a buffer": Write(lambda model: model.shift.add_(1), True),
    "new buffer": Write(assign_buffer, False),
    "prune": Write(lambda model: prune.l1_unstructured(model.first, "weight", 0.5), False),
    "conversion and back": Write(lambda model: model.double().float().first.weight.mul_(2), False),
    "op in place on another thread": Write(on_other_thread(lambda model: model.first.weight.mul_(2)), True),
    "numpy on another thread": Write(on_other_thread(write_through_numpy), True),
    ".data on another thread": Write(on_other_thread(assign_data), False),
}


def judge_write(write: Write) -> list[str]:
    """Write a weight between two replays, and compare each later call with a twin that gets the same write."""
    model, twin = Net(1), Net(1)
    problems = []
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        for source in INPUTS[:WARM_CALLS]:
            model(source)
            ctx.flush()
        replays = ctx.replay_outcomes[ReplayOutcome.DONE]
        before = model(INPUTS[WARM_CALLS]).clone()
        if ctx.replay_outcomes[ReplayOutcome.DONE] == replays or is_gate_open(ctx):
            problems.append("no replay with a closed gate comes before the write")
        write.run(model)
        write.run(twin)
        replays = ctx.replay_outcomes[ReplayOutcome.DONE]
        for call, source in enumerate(INPUTS[WARM_CALLS:]):
            result = model(source)
            if call == 0 and torch.equal(result, before):
                problems.append("the write changes no result")
            if call == 0 and (ctx.replay_outcomes[ReplayOutcome.DONE] > replays) != write.has_replay:
                problems.append(f"the call after the write {'runs eagerly' if write.has_replay else 'replays'}")
            if not torch.equal(result, twin(source)):
                problems.append("a call after the write gives a wrong result")
    return problems


def judge_swap() -> list[str]:
    """Swap a weight that a plan holds, which PyTorch refuses, and compare the next call with a twin."""
    model, twin = Net(1), Net(1)
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        for source in INPUTS[:WARM_CALLS]:
            model(source)
            ctx.flush()
        try:
            torch.utils.swap_tensors(model.first.weight, nn.Parameter(OTHER["first.weight"].clone()))
        except RuntimeError:
            return [] if torch.equal(model(INPUTS[0]), twin(INPUTS[0])) else ["the refused swap changes the result"]
    return ["PyTorch swaps a weight that a plan holds"]


def judge_replays() -> list[str]:
    """Read the gate between the calls of a loop with a loss, and count its replays."""
    model, twin = Net(1), Net(1)
    problems = []
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        if not is_gate_open(ctx):
            problems.append("the gate is closed before the first forward")
        for source in INPUTS:
            result = model(source)
            if is_gate_open(ctx):
                problems.append("the gate is open after a forward")
            functional.cross_entropy(result, LABELS)
            if not torch.equal(result, twin(source)):
                problems.append("a call gives a wrong result")
            ctx.flush()
        if ctx.replay_outcomes[ReplayOutcome.DONE] < LATE_CALLS:
            problems.append(f"the loop replays {ctx.replay_outcomes[ReplayOutcome.DONE]} of {len(INPUTS)} calls")
        key = ctx._dispatch_key
    if torch._C._dispatch_tls_is_dispatch_key_included(key):
        problems.append("the gate is open after the session")
    return problems


def judge_inference_mode() -> list[str]:
    """Enter inference_mode for each batch, whose end puts back the gate of its start, and read the gate in the body."""
    model, twin = Net(1), Net(1)
    problems = []
    with CrucibleNative() as ctx:
        ctx.enable_region_replay(model)
        for source in INPUTS:
            with torch.inference_mode():
                result = model(source)
                if is_gate_open(ctx):
                    problems.append("the gate is open after a forward in inference_mode")
                if not torch.equal(result, twin(source)):
                    problems.append("a call gives a wrong result")
            ctx.flush()
        if ctx.replay_outcomes[ReplayOutcome.DONE] < LATE_CALLS:
            problems.append(f"the loop replays {ctx.replay_outcomes[ReplayOutcome.DONE]} of {len(INPUTS)} calls")
    return problems


def judge_unrecorded() -> list[str]:
    """Run an eager forward in a body of unrecorded(), which records nothing with an open gate too."""
    model = Net(1)
    problems = []
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        with ctx.unrecorded():
            for source in INPUTS:
                model(source)
            if ctx._dispatch.get_mode() != TlsMode.INACTIVE:
                problems.append("a forward changes the mode of the body")
        ctx.flush()
        if ctx.is_compiled() or ctx.active_num_ops() != 0:
            problems.append("the ops of the body make a region")
        if ctx._dispatch.get_mode() != TlsMode.RECORD:
            problems.append("the end of the body does not give the mode back")
    return problems


def judge_refused() -> list[str]:
    """Call a refused model, read the gate inside its forward, and read the text of the refusal."""
    records: list[logging.LogRecord] = []
    handler = logging.Handler()
    handler.emit = records.append  # type: ignore[method-assign]
    log = logging.getLogger("crucible_native")
    log.addHandler(handler)
    problems = []
    try:
        with CrucibleNative() as ctx, torch.no_grad():
            model, twin = WatchedNet(1, lambda: is_gate_open(ctx)), Net(1)
            ctx.enable_region_replay(model)
            for source in INPUTS:
                if not torch.equal(model(source), twin(source)):
                    problems.append("a call of the refused model gives a wrong result")
                ctx.flush()
            gates = model.gates
            if ctx.replay_refusal is None or not gates[0] or any(gates[-LATE_CALLS:]):
                problems.append(f"the refusal is {ctx.replay_refusal!r}, and the gates are {gates}")
            model(source=INPUTS[0])
            if model.gates[-1]:
                problems.append("a call with a keyword opens the gate")
    finally:
        log.removeHandler(handler)
    if not any("finds no new region" in record.getMessage() for record in records):
        problems.append("the log does not say that the session records the model no more")
    return problems


def call_under_autocast(model: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Call the model with the ops of a lower precision."""
    with torch.autocast("cpu", torch.bfloat16):
        return model(source)


def judge_unanswered() -> list[str]:
    """Call a model in the ways that no replay answers, read the gate in its forward, and then let it replay."""
    calls: dict[str, Callable[[nn.Module, torch.Tensor], torch.Tensor]] = {
        "with a keyword": lambda model, source: model(source=source),
        "under autocast": call_under_autocast,
    }
    problems = []
    for name, call in calls.items():
        with CrucibleNative() as ctx, torch.no_grad():
            model, twin, gates = Net(1), Net(1), []
            hook = model.first.register_forward_hook(lambda *_: gates.append(is_gate_open(ctx)))
            ctx.enable_region_replay(model)
            for source in INPUTS:
                if not torch.equal(call(model, source), call(twin, source)):
                    problems.append(f"a call {name} gives a wrong result")
                ctx.flush()
            # The gate is open before the first exit of the session.
            if any(gates[1:]) or ctx.bg_iterations() != 0:
                problems.append(f"the session records the calls {name}, with the gates {gates}")
            if not ctx.replay_refusals:
                problems.append(f"the session gives no reason for the calls {name}")
            hook.remove()
            for source in INPUTS:
                if not torch.equal(model(source), twin(source)):
                    problems.append(f"a plain call after the calls {name} gives a wrong result")
                ctx.flush()
            if ctx.replay_outcomes[ReplayOutcome.DONE] < LATE_CALLS:
                problems.append(f"the model does not replay after the calls {name}")
    return problems


def train(model: nn.Module, teacher: nn.Module | None, ctx: CrucibleNative, steps: int) -> list[bool]:
    """Train the model for some steps, with the results of a teacher as the target, and read the gate in the first one."""
    optimizer = torch.optim.SGD(model.parameters(), lr=0.01)
    gates = []
    for step in range(steps):
        result = model(INPUTS[step])
        gates.append(is_gate_open(ctx))
        target = torch.zeros(4, WIDTH)
        if teacher is not None:
            with torch.no_grad():
                target = teacher(INPUTS[step])
        functional.mse_loss(result, target).backward()
        gates.append(is_gate_open(ctx))
        optimizer.step()
        optimizer.zero_grad()
        gates.append(is_gate_open(ctx))
        ctx.flush()
    return gates


def judge_training() -> list[str]:
    """Train a model after an evaluation loop, and compare its region with a session that trains alone."""
    regions = []
    problems = []
    for has_evaluation in (False, True):
        model = Net(1)
        with CrucibleNative() as ctx:
            ctx.enable_region_replay(model)
            if has_evaluation:
                with torch.no_grad():
                    for source in INPUTS:
                        model(source)
                        ctx.flush()
                if is_gate_open(ctx):
                    problems.append("the gate is open after the evaluation loop")
            if not all(train(model, None, ctx, 12)):
                problems.append("the gate is closed in the training loop")
            with torch.no_grad():
                model(INPUTS[0])
            if not is_gate_open(ctx):
                problems.append("an evaluation closes the gate after a step of an optimizer")
            train(model, None, ctx, 6)
            regions.append((ctx.active_content_hash(), ctx.active_num_ops(), ctx.is_compiled()))
    if regions[0] != regions[1] or not regions[0][2]:
        problems.append(f"the training alone has the region {regions[0]}, and after an evaluation {regions[1]}")
    return problems


def judge_teacher() -> list[str]:
    """Give a training loop the results of a refused teacher, whose ops belong to the region of the iteration."""
    counts = []
    problems = []
    for is_wrapped in (False, True):
        with CrucibleNative() as ctx:
            teacher = WatchedNet(2, lambda ctx=ctx: is_gate_open(ctx))
            if is_wrapped:
                ctx.enable_region_replay(teacher)
                with torch.no_grad():
                    for source in INPUTS:
                        teacher(source)
                        ctx.flush()
                if ctx.replay_refusal is None or teacher.gates[-1]:
                    problems.append("the teacher runs with an open gate before the training")
            train(Net(1), teacher, ctx, 16)
            if not teacher.gates[-1]:
                problems.append("the teacher runs with a closed gate in the training loop")
            counts.append(ctx.active_num_ops())
    if counts[0] != counts[1] or counts[0] == 0:
        problems.append(f"the region has {counts[0]} ops with a teacher that no one wrapped, and {counts[1]} with it")
    return problems


def judge_attached() -> list[str]:
    """Attach a model, before and after the wrap of another one, and read the gate after each forward."""
    problems = []
    attached, wrapped = Net(1), Net(2)
    with attach(attached) as ctx, torch.no_grad():
        ctx.enable_region_replay(wrapped)
        for source in INPUTS:
            wrapped(source)
            if not is_gate_open(ctx):
                problems.append("a forward closes the gate of a session with an attached model")
            ctx.flush()
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(wrapped)
        for source in INPUTS:
            wrapped(source)
            ctx.flush()
        ctx.bind(attached)
        if not is_gate_open(ctx):
            problems.append("the attach of a model leaves the gate closed")
        for source in INPUTS:
            wrapped(source)
            attached(source)
        if not is_gate_open(ctx):
            problems.append("a forward after the attach closes the gate")
    return problems


def judge_threads() -> list[str]:
    """Call the model and mark an iteration on another thread, and read the gate of both threads."""
    model = Net(1)
    problems = []
    gates = []

    def call_elsewhere(ctx: CrucibleNative) -> None:
        """Call the model eagerly in two ways, mark an iteration, and read the gate of this thread."""
        with torch.no_grad():
            model(INPUTS[0])
            gates.append(is_gate_open(ctx))
        model(INPUTS[0])
        gates.append(is_gate_open(ctx))
        try:
            ctx.mark_iteration()
        except CrucibleWrongThreadError:
            gates.append(is_gate_open(ctx))
        else:
            problems.append("another thread marks an iteration")

    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        for source in INPUTS:
            model(source)
            ctx.flush()
            thread = threading.Thread(target=call_elsewhere, args=(ctx,))
            thread.start()
            thread.join()
            if is_gate_open(ctx):
                problems.append("a call on another thread opens the gate of the session")
        replays = ctx.replay_outcomes[ReplayOutcome.DONE]
    if any(gates) or len(gates) != 3 * len(INPUTS):
        problems.append("a call on another thread opens a gate there")
    if replays < LATE_CALLS:
        problems.append(f"the thread of the session replays {replays} of {len(INPUTS)} calls")
    return problems


def main(names: list[str]) -> int:
    """Run the named cases, or each case, and return 0 when no case has a problem and each name is a case."""
    torch.set_num_threads(1)
    judges: dict[str, Callable[[], list[str]]] = {name: lambda write=write: judge_write(write)
                                                  for name, write in WRITES.items()}
    judges |= {
        "swap of two tensors": judge_swap, "loop that replays": judge_replays, "inference mode": judge_inference_mode,
        "unrecorded body": judge_unrecorded, "refused model": judge_refused, "unanswered calls": judge_unanswered,
        "training": judge_training, "teacher": judge_teacher, "attached model": judge_attached,
        "threads": judge_threads}
    chosen = {name: judge for name, judge in judges.items() if not names or name in names}
    has_problem = not chosen.keys() >= set(names)
    if has_problem:
        print(f"  FAIL: no case has the name {sorted(set(names) - chosen.keys())}", flush=True)
    for name, judge in chosen.items():
        for problem in dict.fromkeys(judge()):
            has_problem = True
            print(f"  FAIL: {name}: {problem}", flush=True)
    if not has_problem:
        print(f"test_record_gate: each of the {len(chosen)} cases passed", flush=True)
    return int(has_problem)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

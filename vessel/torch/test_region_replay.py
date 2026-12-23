#!/usr/bin/env python3
"""A forward of a wrapped module replays the active region through the kernels of ATen, or runs eagerly.

CrucibleNative.enable_region_replay wraps the forward of a module before the
Vigil forms its region.  Each eager forward marks its entry, so the region
starts at the forward.  With no plan, a call runs eagerly, verifies that one
forward is one iteration of the region, pins the Python state of the module
and prepares a plan through the replay module, which watches the dicts of
the pins.  Each later call of tensor arguments under no_grad goes to the
replay module, which checks the epoch of the watched dicts, binds each
external slot to the tensor of the call that the plan names, and runs each
op of depth zero through its ATen kernel at the CPU key.  Any refusal ran no
op, and the forward runs eagerly.  Each case of a stale state checks the
watch against the Python pins (ReplayPins.refusal), the oracle: the two give
one verdict.

The checks run in child processes, with one intra-op thread and one inter-op
thread in each, so the replay and the eager forward run the same kernels in
the same order on one thread:

    equal      the mlp_infer model of bench_e2e, three equal hidden layers: the
               rarest window of the detector is the head layer, so with no
               mark its region would start inside the forward.  The replay
               gives the bits of the eager forward, with the outcome DONE, and
               the watch and the pins both hold
    distinct   a model whose layers differ gives the same with its own region
    shape      an input of another batch size runs eagerly with the outcome
               BINDING, and gives the eager result
    grad       the entry refuses grad mode with the outcome GRAD_MODE, and the
               wrapped forward under grad mode runs eagerly
    lists      a model of linear, layer norm, permute and reshape, each op
               with one list of integers, gives the bits of the eager forward
               with DONE
    two lists  conv1d takes three lists of integers in four slots, which fit
               the entry.  The tail of the op holds the length of each list,
               so the replay gives the bits of the eager forward with DONE
    overflow   conv2d takes seven integers, more than an entry holds.  The
               tail holds the scalars past the entry and the lengths of the
               lists, so the replay gives the bits of the eager forward
    refused    a view to twenty dimensions gives a tensor that no record
               describes.  One prepare gives the outcome ARGUMENT_KIND, and the
               forward runs eagerly from then on
    refused first
               the same for the first op of a forward: the region starts at it,
               so one prepare refuses it, and not one for each call
    storage    a parameter whose storage changes after the verify (.data of a
               copy) gives BINDING, and the forward runs eagerly with the new
               weights
    swap       two weights of one shape that trade places keep their storages.
               The watch and the pin of the owners refuse the call, and it
               runs eagerly with the swapped weights
    extra      a loop with an op after the forward has a region that holds the
               forward alone, so the calls replay, and each one gives the
               eager result
    training   train() after the verify flips dropout.  The watch and the
               training pin refuse the call, and it gives the result of
               dropout
    modules    a ReLU replaced by a Tanh has no parameter.  The watch and the
               pin of the owners refuse the call, and it gives the result of
               the Tanh
    hooks      a forward hook on a layer after the verify.  The watch and the
               hook pin refuse the call, and the hook runs
    counter    a loop that writes an attribute of the module before each call
               never replays, and the counts of the watch show the writes and
               the stale calls
    self write a forward that writes its own attribute (self.calls += 1)
               is refused with the name of the dict and of the key.  It never
               replays, and the call that found the write gives its result
    freed      a layer deleted from a Sequential is a write to the watched
               _modules of its parent: the watch and the pins refuse
    global hook
               a hook in the global table of PyTorch: the watch and the hook
               pin refuse
    unpinned   a write to a module that no plan pins leaves the plan live
    memory     a chain of 24 linear layers and activations holds two
               activations at its peak in the eager forward.  A replay frees
               each tensor right after its last op, so its peak is at most one
               activation higher.  The profiler of PyTorch counts the bytes of
               each allocation and of each free, so the numbers are exact
    autocast   a call under autocast to bfloat16 gives DISPATCH_STATE, and the
               result of autocast
    inference  a call under inference mode gives DISPATCH_STATE, and runs
               eagerly
    sessions   ten sessions in one process, more than the eight dict watchers
               of an interpreter, each wrap a model and replay it.  The
               process loads the replay module one time, and the module takes
               one watcher id
    execs      ten more execs of the module in one process take the watcher
               of the first.  The free of these module objects keeps the
               watch and the plans of the live one, so a session replays

Usage:
    python test_region_replay.py

Exit 0 when each check passes, 1 otherwise.
"""

from __future__ import annotations

import os
import subprocess
import sys
from pathlib import Path

# A caller starts this file by its path, so the vessel directory is not always
# on the import path.
VESSEL_DIRECTORY = Path(__file__).resolve().parent

# The most seconds of a child.
CHILD_SECONDS = 600

PRELUDE = """
import sys
sys.path.insert(0, sys.argv[1])
import torch
import torch.nn as nn
torch.set_num_threads(1)
torch.set_num_interop_threads(1)
torch.manual_seed(42)
from crucible_native import CrucibleNative, ReplayFollow, ReplayOutcome

def mlp():
    layers = []
    for _ in range(3):
        layers += [nn.Linear(128, 128), nn.ReLU()]
    layers += [nn.Linear(128, 10)]
    return nn.Sequential(*layers).eval()

def reach_replay(ctx, model, inputs):
    for _ in range(64):
        with torch.no_grad():
            model(inputs)
        ctx.flush()
        if ctx.is_compiled():
            return True
    return False

def done(ctx):
    return ctx.replay_outcomes[ReplayOutcome.DONE]

def wrap_and_verify(ctx, model, inputs):
    # The call after the Vigil replays verifies and prepares the plan, and the
    # first follows of the plan (ReplayFollow.first) run next, so the call
    # after this function is a replay.
    ctx.enable_region_replay(model)
    replays = reach_replay(ctx, model, inputs)
    for _ in range(1 + ReplayFollow().first):
        with torch.no_grad():
            model(inputs)
    return replays

def watched_call(ctx, call):
    # The verdict of the Python pins before the call (the oracle), the count
    # of the calls that the watch sent eagerly as STALE, and the result.
    verdict = ctx.replay_pins_refusal()
    before = ctx.replay_outcomes[ReplayOutcome.STALE]
    with torch.no_grad():
        result = call()
    return verdict, ctx.replay_outcomes[ReplayOutcome.STALE] - before, result
"""

EQUAL = PRELUDE + """
model = mlp()
inputs = torch.randn(32, 128)
with torch.no_grad():
    eager = model(inputs)
with CrucibleNative() as ctx:
    print(f"the session replays: {wrap_and_verify(ctx, model, inputs)}", flush=True)
    before = done(ctx)
    verdict, stale, replayed = watched_call(ctx, lambda: model(inputs))
    print(f"the outcome is DONE: {done(ctx) == before + 1}", flush=True)
    print(f"the watch and the pins hold: {verdict is None and stale == 0}", flush=True)
    print(f"the replay gives the bits of eager: {torch.equal(replayed, eager)}", flush=True)
print("the child ended", flush=True)
"""

DISTINCT = PRELUDE + """
model = nn.Sequential(nn.Linear(128, 96), nn.ReLU(), nn.Linear(96, 64), nn.ReLU(), nn.Linear(64, 10)).eval()
inputs = torch.randn(32, 128)
with torch.no_grad():
    eager = model(inputs)
with CrucibleNative() as ctx:
    print(f"the session replays: {wrap_and_verify(ctx, model, inputs)}", flush=True)
    before = done(ctx)
    with torch.no_grad():
        replayed = model(inputs)
    print(f"the outcome is DONE: {done(ctx) == before + 1}", flush=True)
    print(f"the replay gives the bits of eager: {torch.equal(replayed, eager)}", flush=True)
print("the child ended", flush=True)
"""

SHAPE = PRELUDE + """
model = mlp()
inputs = torch.randn(32, 128)
other = torch.randn(16, 128)
with torch.no_grad():
    eager = model(other)
with CrucibleNative() as ctx:
    wrap_and_verify(ctx, model, inputs)
    with torch.no_grad():
        result = model(other)
    print(f"the outcome is BINDING: {ctx.replay_outcomes[ReplayOutcome.BINDING] == 1}", flush=True)
    print(f"another shape gives the eager result: {torch.equal(result, eager)}", flush=True)
print("the child ended", flush=True)
"""

GRAD = PRELUDE + """
model = mlp()
inputs = torch.randn(32, 128)
with torch.no_grad():
    eager = model(inputs)
with CrucibleNative() as ctx:
    wrap_and_verify(ctx, model, inputs)
    with torch.enable_grad():
        outcome = ctx._dispatch.replay_module().replay(ctx._handle, ctx._replay_planned[0].state, inputs)
        result = model(inputs)
    print(f"the entry refuses grad mode: {outcome == ReplayOutcome.GRAD_MODE}", flush=True)
    print(f"grad mode runs eagerly: {torch.equal(result.detach(), eager) and result.requires_grad}", flush=True)
print("the child ended", flush=True)
"""

LISTS = PRELUDE + """
class Lists(nn.Module):
    def __init__(self):
        super().__init__()
        self.inner = nn.Linear(16, 16)
        self.norm = nn.LayerNorm(16)
    def forward(self, x):
        y = self.norm(self.inner(x)).relu()
        return y.permute(0, 2, 1).reshape(y.shape[0], -1)

model = Lists().eval()
inputs = torch.randn(2, 4, 16)
with torch.no_grad():
    eager = model(inputs)
with CrucibleNative() as ctx:
    print(f"the session replays: {wrap_and_verify(ctx, model, inputs)}", flush=True)
    before = done(ctx)
    with torch.no_grad():
        replayed = model(inputs)
    print(f"the outcome is DONE: {done(ctx) == before + 1}", flush=True)
    print(f"the replay gives the bits of eager: {torch.equal(replayed, eager)}", flush=True)
print("the child ended", flush=True)
"""

TWO_LISTS = PRELUDE + """
# conv1d takes three lists of one integer each (stride, padding, dilation) and
# groups: four slots, which fit the entry.  The tail of the op holds the
# length of each list, so the replay splits the slots into the three lists.
model = nn.Sequential(nn.Conv1d(4, 8, kernel_size=3, padding=1), nn.ReLU()).eval()
inputs = torch.randn(2, 4, 16)
with torch.no_grad():
    eager = model(inputs)
with CrucibleNative() as ctx:
    print(f"the session replays: {wrap_and_verify(ctx, model, inputs)}", flush=True)
    before = done(ctx)
    with torch.no_grad():
        replayed = model(inputs)
    print(f"the outcome is DONE: {done(ctx) == before + 1}", flush=True)
    print(f"the replay gives the bits of eager: {torch.equal(replayed, eager)}", flush=True)
print("the child ended", flush=True)
"""

OVERFLOW = PRELUDE + """
# conv2d takes seven integers: more than an entry holds.  Its tail holds the
# scalars from the position 4 on (the dilation and groups, structural) and
# the length of each of its three lists, so the replay rebuilds each
# argument.
model = nn.Sequential(nn.Conv2d(3, 4, kernel_size=3, padding=1), nn.ReLU()).eval()
inputs = torch.randn(2, 3, 8, 8)
with torch.no_grad():
    eager = model(inputs)
with CrucibleNative() as ctx:
    print(f"the session replays: {wrap_and_verify(ctx, model, inputs)}", flush=True)
    before = done(ctx)
    with torch.no_grad():
        replayed = model(inputs)
    print(f"the outcome is DONE: {done(ctx) == before + 1}", flush=True)
    print(f"the replay gives the bits of eager: {torch.equal(replayed, eager)}", flush=True)
print("the child ended", flush=True)
"""

REFUSED = PRELUDE + """
# A view to twenty dimensions gives a tensor that no record describes, because
# a record holds at most eight.  The region holds an op with no name in its
# place, and the prepare refuses that op.
class Wide(nn.Module):
    def __init__(self):
        super().__init__()
        self.inner = nn.Linear(16, 16)
    def forward(self, x):
        y = self.inner(x).relu()
        return y.view([1] * 19 + [y.numel()]).sum(-1)

model = Wide().eval()
inputs = torch.randn(4, 16)
with torch.no_grad():
    eager = model(inputs)
with CrucibleNative() as ctx:
    wrap_and_verify(ctx, model, inputs)
    with torch.no_grad():
        result = model(inputs)
    print(f"one prepare gives ARGUMENT_KIND: {ctx.prepare_outcomes[ReplayOutcome.ARGUMENT_KIND] == 1}", flush=True)
    text = str(ctx.replay_refusal)
    line = Wide.forward.__code__.co_firstlineno + 2
    is_named = 'a tensor that the record cannot describe' in text and text.endswith(f'(<string>:{line})')
    print(f"the reason names the tensor and the line: {is_named} {text}", flush=True)
    print(f"no replay ran: {ctx.replay_outcomes[ReplayOutcome.DONE] == 0}", flush=True)
    print(f"the refused region gives the eager result: {torch.equal(result, eager)}", flush=True)
print("the child ended", flush=True)
"""

# The first op of the forward makes a tensor that no record describes, so the
# region holds an op with no name in its place.  That op takes the mark of the
# entry of the forward, so the region starts at the forward, and one prepare
# refuses it.  With the mark on the op after it, each call would run a traced
# forward and a prepare for nothing.
REFUSED_FIRST = PRELUDE + """
class Late(nn.Module):
    def __init__(self):
        super().__init__()
        self.inner = nn.Linear(16, 16)
    def forward(self, x):
        torch.empty(4, device="meta")
        return self.inner(x).relu()

model = Late().eval()
inputs = torch.randn(4, 16)
with CrucibleNative() as ctx:
    ctx.enable_region_replay(model)
    for _ in range(32):
        with torch.no_grad():
            model(inputs)
        ctx.flush()
    prepares = {outcome.name: count for outcome, count in ctx.prepare_outcomes.items() if count}
    print(f"one prepare refuses the first op: {prepares == {'ARGUMENT_KIND': 1}} {prepares}", flush=True)
    line = Late.forward.__code__.co_firstlineno + 1
    text = str(ctx.replay_refusal)
    print(f"the reason names its line: {text.endswith(f'(<string>:{line})')} {text}", flush=True)
print("the child ended", flush=True)
"""

STORAGE = PRELUDE + """
model = mlp()
inputs = torch.randn(32, 128)
with CrucibleNative() as ctx:
    wrap_and_verify(ctx, model, inputs)
    first = model[0]
    # The new storage and its set_data are ops that the Vigil does not see,
    # so the Vigil still replays its region at the next forward.
    with torch._C._ExcludeDispatchKeyGuard(torch._C.DispatchKeySet(torch._C.DispatchKey.Crucible)):
        first.weight.data = first.weight.data.clone() * 2.0
    before = done(ctx)
    with torch.no_grad():
        result = model(inputs)
    print(f"the outcome is BINDING: {ctx.replay_outcomes[ReplayOutcome.BINDING] == 1}", flush=True)
    print(f"no replay ran: {done(ctx) == before}", flush=True)
with torch.no_grad():
    eager = model(inputs)
print(f"the new weights give the eager result: {torch.equal(result, eager)}", flush=True)
print("the child ended", flush=True)
"""

SWAP = PRELUDE + """
model = mlp()
inputs = torch.randn(32, 128)
with CrucibleNative() as ctx:
    wrap_and_verify(ctx, model, inputs)
    second = model[2].weight
    model[2].weight = model[4].weight
    model[4].weight = second
    before = done(ctx)
    verdict, stale, result = watched_call(ctx, lambda: model(inputs))
    print(f"the watch and the owners pin refuse: {verdict == 'owners' and stale == 1}", flush=True)
    print(f"no replay ran: {done(ctx) == before}", flush=True)
with torch.no_grad():
    eager = model(inputs)
print(f"the swapped weights give the eager result: {torch.equal(result, eager)}", flush=True)
print("the child ended", flush=True)
"""

EXTRA = PRELUDE + """
model = mlp()
inputs = torch.randn(32, 128)
with torch.no_grad():
    eager = model(inputs)
with CrucibleNative() as ctx:
    ctx.enable_region_replay(model)
    results = []
    for _ in range(64):
        with torch.no_grad():
            out = model(inputs)
            out.sum()
        results.append(out)
        ctx.flush()
    print(f"the session replays: {ctx.is_compiled()}", flush=True)
    print(f"the calls replay: {ctx.replay_outcomes[ReplayOutcome.DONE] > 32}", flush=True)
    print(f"each forward gives the eager result: {all(torch.equal(out, eager) for out in results)}", flush=True)
print("the child ended", flush=True)
"""

# Each case below replays once after the verify, so the plan is live, then
# changes one Python state that a replay skips.  A replay of the plan would
# give the result of the old state.
TRAINING = PRELUDE + """
model = nn.Sequential(nn.Linear(128, 128), nn.Dropout(0.5), nn.ReLU(), nn.Linear(128, 10)).eval()
inputs = torch.randn(32, 128)
with CrucibleNative() as ctx:
    wrap_and_verify(ctx, model, inputs)
    with torch.no_grad():
        model(inputs)
    model.train()
    torch.manual_seed(7)
    verdict, stale, result = watched_call(ctx, lambda: model(inputs))
    print(f"the watch and the training pin refuse: {verdict == 'training' and stale == 1}", flush=True)
torch.manual_seed(7)
with torch.no_grad():
    eager = model(inputs)
print(f"dropout runs: {torch.equal(result, eager)}", flush=True)
print("the child ended", flush=True)
"""

MODULES = PRELUDE + """
model = mlp()
inputs = torch.randn(32, 128)
with CrucibleNative() as ctx:
    wrap_and_verify(ctx, model, inputs)
    with torch.no_grad():
        model(inputs)
    model[1] = nn.Tanh()
    verdict, stale, result = watched_call(ctx, lambda: model(inputs))
    print(f"the watch and the owners pin refuse: {verdict == 'owners' and stale == 1}", flush=True)
with torch.no_grad():
    eager = model(inputs)
print(f"the tanh runs: {torch.equal(result, eager)}", flush=True)
print("the child ended", flush=True)
"""

HOOKS = PRELUDE + """
model = mlp()
inputs = torch.randn(32, 128)
with CrucibleNative() as ctx:
    wrap_and_verify(ctx, model, inputs)
    with torch.no_grad():
        model(inputs)
    model[2].register_forward_hook(lambda module, args, output: output * 2.0)
    verdict, stale, result = watched_call(ctx, lambda: model(inputs))
    print(f"the watch and the hook pin refuse: {verdict == 'hooks' and stale == 1}", flush=True)
with torch.no_grad():
    eager = model(inputs)
print(f"the hook runs: {torch.equal(result, eager)}", flush=True)
print("the child ended", flush=True)
"""

# A loop that writes a plain attribute of the module before each call writes
# the watched __dict__ of the module, so the module never replays, and the
# counts of the watch show why.
COUNTER = PRELUDE + """
model = mlp()
inputs = torch.randn(32, 128)
with CrucibleNative() as ctx:
    wrap_and_verify(ctx, model, inputs)
    counts = ctx.replay_counts()
    before = done(ctx)
    for step in range(4):
        model.step = step
        with torch.no_grad():
            model(inputs)
    after = ctx.replay_counts()
    print(f"no replay ran: {done(ctx) == before}", flush=True)
    writes = after['watched_writes'] - counts['watched_writes']
    stale = after['stale_calls'] - counts['stale_calls']
    print(f"the watch counts the writes: {writes >= 4 and stale == 4}", flush=True)
print("the child ended", flush=True)
"""

# A forward that writes its own attribute (self.calls += 1) would replay with
# no write, because a replay runs no Python.  The armed eager forward sees the
# write to the watched __dict__.  So the module never replays, and the reason
# names the dict and the key.
SELF_WRITE = PRELUDE + """
class Counted(nn.Module):
    def __init__(self):
        super().__init__()
        self.inner = nn.Linear(16, 16)
        self.calls = 0
    def forward(self, x):
        self.calls += 1
        return self.inner(x).relu()

model = Counted().eval()
inputs = torch.randn(8, 16)
calls = 0
with CrucibleNative() as ctx:
    ctx.enable_region_replay(model)
    for _ in range(64):
        calls += 1
        with torch.no_grad():
            model(inputs)
        if ctx.replay_refusal is not None:
            break
        ctx.flush()
    for _ in range(4):
        calls += 1
        with torch.no_grad():
            model(inputs)
    text = str(ctx.replay_refusal)
    print(f"the wrap refuses: {'__dict__' in text and repr('calls') in text} {text}", flush=True)
    print(f"no replay ran: {done(ctx) == 0 and ctx.prepare_outcomes[ReplayOutcome.DONE] == 0}", flush=True)
    print(f"each call ran the forward: {model.calls == calls}", flush=True)
print("the child ended", flush=True)
"""

# A submodule deleted from _modules is a write to the watched _modules of its
# parent, so the plan is stale before the dicts of the submodule go.
FREED = PRELUDE + """
model = mlp()
inputs = torch.randn(32, 128)
with CrucibleNative() as ctx:
    wrap_and_verify(ctx, model, inputs)
    with torch.no_grad():
        model(inputs)
    del model[5]
    verdict, stale, result = watched_call(ctx, lambda: model(inputs))
    print(f"the watch and the owners pin refuse: {verdict == 'owners' and stale == 1}", flush=True)
with torch.no_grad():
    eager = model(inputs)
print(f"the shorter model gives the eager result: {torch.equal(result, eager)}", flush=True)
print("the child ended", flush=True)
"""

# A hook in the global table of PyTorch after the plan is a write to a
# watched global dict.
GLOBAL_HOOK = PRELUDE + """
model = mlp()
inputs = torch.randn(32, 128)
with CrucibleNative() as ctx:
    wrap_and_verify(ctx, model, inputs)
    with torch.no_grad():
        model(inputs)
    handle = torch.nn.modules.module.register_module_forward_hook(lambda module, args, output: output)
    verdict, stale, result = watched_call(ctx, lambda: model(inputs))
    handle.remove()
    print(f"the watch and the hook pin refuse: {verdict == 'hooks' and stale == 1}", flush=True)
with torch.no_grad():
    eager = model(inputs)
print(f"the global hook gives the eager result: {torch.equal(result, eager)}", flush=True)
print("the child ended", flush=True)
"""

# A write to a module that no plan pins is no event of the watch, so the
# plan replays.
UNPINNED = PRELUDE + """
model = mlp()
other = mlp()
inputs = torch.randn(32, 128)
with torch.no_grad():
    eager = model(inputs)
with CrucibleNative() as ctx:
    wrap_and_verify(ctx, model, inputs)
    with torch.no_grad():
        model(inputs)
    other.train()
    other[0].weight = nn.Parameter(other[0].weight.detach().clone())
    before = done(ctx)
    verdict, stale, result = watched_call(ctx, lambda: model(inputs))
    print(f"the watch and the pins hold: {verdict is None and stale == 0}", flush=True)
    print(f"the outcome is DONE: {done(ctx) == before + 1}", flush=True)
    print(f"the replay gives the bits of eager: {torch.equal(result, eager)}", flush=True)
print("the child ended", flush=True)
"""

MEMORY = PRELUDE + """
from torch.profiler import ProfilerActivity, profile

WIDTH, ROWS, LAYERS = 64, 1024, 24
ACTIVATION = WIDTH * ROWS * 4

def peak_of(call):
    # The most bytes that the allocations of the call held at one time.
    with profile(activities=[ProfilerActivity.CPU], profile_memory=True) as profiled:
        call()
    events = [event for event in profiled.profiler.kineto_results.events() if event.name() == "[memory]"]
    held = peak = 0
    for event in sorted(events, key=lambda event: event.start_ns()):
        held += event.nbytes()
        peak = max(peak, held)
    return peak

model = nn.Sequential(*(layer for _ in range(LAYERS) for layer in (nn.Linear(WIDTH, WIDTH), nn.Tanh()))).eval()
inputs = torch.randn(ROWS, WIDTH)
with torch.no_grad():
    eager_result = model(inputs)
    eager = peak_of(lambda: model(inputs))
with CrucibleNative() as ctx:
    wrap_and_verify(ctx, model, inputs)
    before = done(ctx)
    with torch.no_grad():
        replay = peak_of(lambda: model(inputs))
        result = model(inputs)
    print(f"the two calls are replays: {done(ctx) == before + 2}", flush=True)
    print(f"the eager forward holds two activations: {eager // ACTIVATION == 2}", flush=True)
    print(f"the replay holds at most one activation more: {replay <= eager + ACTIVATION} {replay} {eager}", flush=True)
    print(f"the replay gives the bits of eager: {torch.equal(result, eager_result)}", flush=True)
print("the child ended", flush=True)
"""

AUTOCAST = PRELUDE + """
model = mlp()
inputs = torch.randn(32, 128)
with CrucibleNative() as ctx:
    wrap_and_verify(ctx, model, inputs)
    with torch.no_grad():
        model(inputs)
    with torch.no_grad(), torch.autocast("cpu", dtype=torch.bfloat16):
        result = model(inputs)
    print(f"the outcome is DISPATCH_STATE: {ctx.replay_outcomes[ReplayOutcome.DISPATCH_STATE] == 1}", flush=True)
with torch.no_grad(), torch.autocast("cpu", dtype=torch.bfloat16):
    eager = model(inputs)
print(f"autocast runs: {result.dtype == torch.bfloat16 and torch.equal(result, eager)}", flush=True)
print("the child ended", flush=True)
"""

INFERENCE = PRELUDE + """
model = mlp()
inputs = torch.randn(32, 128)
with torch.no_grad():
    eager = model(inputs)
with CrucibleNative() as ctx:
    wrap_and_verify(ctx, model, inputs)
    before = done(ctx)
    with torch.no_grad():
        model(inputs)
    with torch.inference_mode():
        result = model(inputs)
    print(f"the outcome is DISPATCH_STATE: {ctx.replay_outcomes[ReplayOutcome.DISPATCH_STATE] == 1}", flush=True)
    print(f"one replay ran: {done(ctx) == before + 1}", flush=True)
print(f"inference mode runs eagerly: {result.is_inference() and torch.equal(result, eager)}", flush=True)
print("the child ended", flush=True)
"""

SESSIONS = PRELUDE + """
each_replays = True
for session in range(10):
    model = mlp()
    inputs = torch.randn(32, 128)
    with torch.no_grad():
        eager = model(inputs)
    with CrucibleNative() as ctx:
        replays = wrap_and_verify(ctx, model, inputs)
        before = done(ctx)
        with torch.no_grad():
            replayed = model(inputs)
        each_replays = each_replays and replays and done(ctx) == before + 1 and torch.equal(replayed, eager)
print(f"ten sessions in one process replay: {each_replays}", flush=True)
print("the child ended", flush=True)
"""

EXECS = PRELUDE + """
import gc
import importlib.util
from pathlib import Path
with CrucibleNative() as ctx:
    path = Path(ctx._dispatch.replay_module().__file__)
modules = []
loaded = True
try:
    for _ in range(10):
        spec = importlib.util.spec_from_file_location("_crucible_replay", path)
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        modules.append(module)
except RuntimeError:
    loaded = False
print(f"ten more execs of the module load: {loaded}", flush=True)
modules.clear()
module = None
gc.collect()
model = mlp()
inputs = torch.randn(32, 128)
with torch.no_grad():
    eager = model(inputs)
with CrucibleNative() as ctx:
    replays = wrap_and_verify(ctx, model, inputs)
    before = done(ctx)
    with torch.no_grad():
        replayed = model(inputs)
    print(f"the free of the execs keeps the watch: {replays and done(ctx) == before + 1}", flush=True)
    print(f"the replay gives the bits of eager: {torch.equal(replayed, eager)}", flush=True)
print("the child ended", flush=True)
"""

CASES = {
    "equal": (EQUAL, ("the session replays: True", "the outcome is DONE: True",
                      "the watch and the pins hold: True", "the replay gives the bits of eager: True")),
    "distinct": (DISTINCT, ("the session replays: True", "the outcome is DONE: True",
                            "the replay gives the bits of eager: True")),
    "shape": (SHAPE, ("the outcome is BINDING: True", "another shape gives the eager result: True")),
    "grad": (GRAD, ("the entry refuses grad mode: True", "grad mode runs eagerly: True")),
    "lists": (LISTS, ("the session replays: True", "the outcome is DONE: True",
                      "the replay gives the bits of eager: True")),
    "two lists": (TWO_LISTS, ("the session replays: True", "the outcome is DONE: True",
                              "the replay gives the bits of eager: True")),
    "overflow": (OVERFLOW, ("the session replays: True", "the outcome is DONE: True",
                            "the replay gives the bits of eager: True")),
    "refused": (REFUSED, ("one prepare gives ARGUMENT_KIND: True", "the reason names the tensor and the line: True",
                          "no replay ran: True",
                          "the refused region gives the eager result: True")),
    "refused first": (REFUSED_FIRST, ("one prepare refuses the first op: True", "the reason names its line: True")),
    "storage": (STORAGE, ("the outcome is BINDING: True", "no replay ran: True",
                          "the new weights give the eager result: True")),
    "swap": (SWAP, ("the watch and the owners pin refuse: True", "no replay ran: True",
                    "the swapped weights give the eager result: True")),
    "extra": (EXTRA, ("the session replays: True", "the calls replay: True",
                      "each forward gives the eager result: True")),
    "training": (TRAINING, ("the watch and the training pin refuse: True", "dropout runs: True")),
    "modules": (MODULES, ("the watch and the owners pin refuse: True", "the tanh runs: True")),
    "hooks": (HOOKS, ("the watch and the hook pin refuse: True", "the hook runs: True")),
    "counter": (COUNTER, ("no replay ran: True", "the watch counts the writes: True")),
    "self write": (SELF_WRITE, ("the wrap refuses: True", "no replay ran: True",
                                "each call ran the forward: True")),
    "freed": (FREED, ("the watch and the owners pin refuse: True", "the shorter model gives the eager result: True")),
    "global hook": (GLOBAL_HOOK, ("the watch and the hook pin refuse: True",
                                  "the global hook gives the eager result: True")),
    "unpinned": (UNPINNED, ("the watch and the pins hold: True", "the outcome is DONE: True",
                            "the replay gives the bits of eager: True")),
    "memory": (MEMORY, ("the two calls are replays: True", "the eager forward holds two activations: True",
                        "the replay holds at most one activation more: True",
                        "the replay gives the bits of eager: True")),
    "autocast": (AUTOCAST, ("the outcome is DISPATCH_STATE: True", "autocast runs: True")),
    "inference": (INFERENCE, ("the outcome is DISPATCH_STATE: True", "one replay ran: True",
                              "inference mode runs eagerly: True")),
    "sessions": (SESSIONS, ("ten sessions in one process replay: True",)),
    "execs": (EXECS, ("ten more execs of the module load: True", "the free of the execs keeps the watch: True",
                      "the replay gives the bits of eager: True")),
}


def run_child(code: str) -> subprocess.CompletedProcess[str] | None:
    """Run CODE in a child interpreter with the vessel directory, and give its result, or None after a timeout."""
    try:
        return subprocess.run([sys.executable, "-E", "-B", "-c", code, str(VESSEL_DIRECTORY)],
                              env=dict(os.environ), capture_output=True, text=True, timeout=CHILD_SECONDS,
                              check=False)
    except subprocess.TimeoutExpired:
        return None


def main() -> int:
    """Run each case and report."""
    problems: list[str] = []
    for name, (code, markers) in CASES.items():
        child = run_child(code)
        if child is None:
            problems.append(f"{name}: the child did not end in {CHILD_SECONDS} s")
            continue
        if child.returncode != 0:
            problems.append(f"{name}: the child ends with {child.returncode}: {child.stderr[-2000:]!r}")
        for marker in (*markers, "the child ended"):
            if marker not in child.stdout:
                problems.append(f"{name}: the child does not print {marker!r}: {child.stdout!r}")
    for line in problems:
        print(f"  FAIL: {line}")
    if problems:
        return 1
    print("test_region_replay: each check passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())

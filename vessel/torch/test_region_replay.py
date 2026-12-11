#!/usr/bin/env python3
"""A forward of a wrapped module replays the active region through the kernels of ATen, or runs eagerly.

CrucibleNative.enable_region_replay wraps the forward of a module before the
Vigil forms its region.  Each eager forward marks its entry, so the region
starts at the forward.  With no plan, a call runs eagerly, verifies that one
forward is one iteration of the region, pins the Python state of the module
and prepares a plan.  Each later call of tensor arguments under no_grad
checks the pins, and goes to crucible_dispatch_replay_region, which binds
each external slot to the tensor of the call that the plan names, and runs
each op of depth zero through its ATen kernel at the CPU key.  Any refusal
ran no op, and the forward runs eagerly.

The checks run in child processes, with one intra-op thread and one inter-op
thread in each, so the replay and the eager forward run the same kernels in
the same order on one thread:

    equal      the mlp_infer model of bench_e2e, three equal hidden layers: the
               rarest window of the detector is the head layer, so with no
               mark its region would start inside the forward.  The replay
               gives the bits of the eager forward, with the outcome DONE
    distinct   a model whose layers differ gives the same with its own region
    shape      an input of another batch size runs eagerly with the outcome
               BINDING, and gives the eager result
    grad       the entry refuses grad mode with the outcome GRAD_MODE, and the
               wrapped forward under grad mode runs eagerly
    lists      a model of linear, layer norm, permute and reshape, each op
               with one list of integers, gives the bits of the eager forward
               with DONE
    two lists  conv1d takes three lists of integers in four slots, which fit
               the entry.  The record holds no length of a list, so the slots
               cannot tell where one list ends: the prepare gives
               ARGUMENT_KIND, and the forward runs eagerly
    refused    a region with an op of more scalars than an entry holds
               (conv2d, seven integers) gives the prepare outcome
               ARGUMENT_KIND and runs eagerly
    storage    a parameter whose storage changes after the verify (.data of a
               copy) gives BINDING, and the forward runs eagerly with the new
               weights
    swap       two weights of one shape that trade places keep their storages.
               The pin of the owners refuses the call, and it runs eagerly
               with the swapped weights
    extra      a loop with an op after the forward has a region that holds more
               than the forward.  The verify fails, no replay runs, and each
               forward gives the eager result
    training   train() after the verify flips dropout.  The training pin
               refuses the call, and it gives the result of dropout
    modules    a ReLU replaced by a Tanh has no parameter.  The pin of the
               owners refuses the call, and it gives the result of the Tanh
    hooks      a forward hook on a layer after the verify.  The hook pin
               refuses the call, and the hook runs
    autocast   a call under autocast to bfloat16 gives DISPATCH_STATE, and the
               result of autocast
    inference  a call under inference mode gives DISPATCH_STATE, and runs
               eagerly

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
from crucible_native import CrucibleNative, ReplayOutcome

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
    ctx.enable_region_replay(model)
    replays = reach_replay(ctx, model, inputs)
    with torch.no_grad():
        model(inputs)
    return replays
"""

EQUAL = PRELUDE + """
model = mlp()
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
    bound = [parameter for _, parameter in model.named_parameters()]
    with torch.enable_grad():
        outcome = ctx._dispatch.replay_region(ctx._handle, bound, [inputs], torch.empty(0))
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
# groups: four slots, which fit the entry.  The record holds no length of a
# list, so the slots cannot tell where one list ends, and the prepare refuses
# the op.  This refusal keeps two calls that split the same slots another way
# from replaying as one.
model = nn.Sequential(nn.Conv1d(4, 8, kernel_size=3, padding=1), nn.ReLU()).eval()
inputs = torch.randn(2, 4, 16)
with torch.no_grad():
    eager = model(inputs)
with CrucibleNative() as ctx:
    wrap_and_verify(ctx, model, inputs)
    with torch.no_grad():
        result = model(inputs)
    print(f"the prepare gives ARGUMENT_KIND: {ctx.prepare_outcomes[ReplayOutcome.ARGUMENT_KIND] >= 1}", flush=True)
    print(f"no replay ran: {ctx.replay_outcomes[ReplayOutcome.DONE] == 0}", flush=True)
    print(f"the refused region gives the eager result: {torch.equal(result, eager)}", flush=True)
print("the child ended", flush=True)
"""

REFUSED = PRELUDE + """
model = nn.Sequential(nn.Conv2d(3, 4, kernel_size=3, padding=1), nn.ReLU()).eval()
inputs = torch.randn(2, 3, 8, 8)
with torch.no_grad():
    eager = model(inputs)
with CrucibleNative() as ctx:
    wrap_and_verify(ctx, model, inputs)
    with torch.no_grad():
        result = model(inputs)
    print(f"the prepare gives ARGUMENT_KIND: {ctx.prepare_outcomes[ReplayOutcome.ARGUMENT_KIND] >= 1}", flush=True)
    print(f"no replay ran: {ctx.replay_outcomes[ReplayOutcome.DONE] == 0}", flush=True)
    print(f"the refused region gives the eager result: {torch.equal(result, eager)}", flush=True)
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
    with torch.no_grad():
        result = model(inputs)
    print(f"the owners pin refuses: {ctx.replay_refusals.get('owners') == 1}", flush=True)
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
    print(f"no replay ran: {sum(ctx.replay_outcomes.values()) == 0}", flush=True)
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
    with torch.no_grad():
        result = model(inputs)
    print(f"the training pin refuses: {ctx.replay_refusals.get('training') == 1}", flush=True)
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
    with torch.no_grad():
        result = model(inputs)
    print(f"the owners pin refuses: {ctx.replay_refusals.get('owners') == 1}", flush=True)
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
    with torch.no_grad():
        result = model(inputs)
    print(f"the hook pin refuses: {ctx.replay_refusals.get('hooks') == 1}", flush=True)
with torch.no_grad():
    eager = model(inputs)
print(f"the hook runs: {torch.equal(result, eager)}", flush=True)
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

CASES = {
    "equal": (EQUAL, ("the session replays: True", "the outcome is DONE: True",
                      "the replay gives the bits of eager: True")),
    "distinct": (DISTINCT, ("the session replays: True", "the outcome is DONE: True",
                            "the replay gives the bits of eager: True")),
    "shape": (SHAPE, ("the outcome is BINDING: True", "another shape gives the eager result: True")),
    "grad": (GRAD, ("the entry refuses grad mode: True", "grad mode runs eagerly: True")),
    "lists": (LISTS, ("the session replays: True", "the outcome is DONE: True",
                      "the replay gives the bits of eager: True")),
    "two lists": (TWO_LISTS, ("the prepare gives ARGUMENT_KIND: True", "no replay ran: True",
                              "the refused region gives the eager result: True")),
    "refused": (REFUSED, ("the prepare gives ARGUMENT_KIND: True", "no replay ran: True",
                          "the refused region gives the eager result: True")),
    "storage": (STORAGE, ("the outcome is BINDING: True", "no replay ran: True",
                          "the new weights give the eager result: True")),
    "swap": (SWAP, ("the owners pin refuses: True", "no replay ran: True",
                    "the swapped weights give the eager result: True")),
    "extra": (EXTRA, ("the session replays: True", "no replay ran: True",
                      "each forward gives the eager result: True")),
    "training": (TRAINING, ("the training pin refuses: True", "dropout runs: True")),
    "modules": (MODULES, ("the owners pin refuses: True", "the tanh runs: True")),
    "hooks": (HOOKS, ("the hook pin refuses: True", "the hook runs: True")),
    "autocast": (AUTOCAST, ("the outcome is DISPATCH_STATE: True", "autocast runs: True")),
    "inference": (INFERENCE, ("the outcome is DISPATCH_STATE: True", "one replay ran: True",
                              "inference mode runs eagerly: True")),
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

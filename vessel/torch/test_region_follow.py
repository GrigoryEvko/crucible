#!/usr/bin/env python3
"""A region replay refuses what it cannot repeat, watches what a forward reads, and follows a sample of its calls.

A replay runs no Python of the forward, so CrucibleNative.enable_region_replay
closes each road around its contract that it can see, and a sampled follow
covers the rest (ReplayFollow):

    host branch   a forward that branches on a tensor value (if x.sum() > 0)
                  reads the value on the host, so the prepare refuses its
                  region with a ReplayContractError that names the op
    item          a forward that multiplies by t.item() refuses the same way
    mutates       a forward that adds to its argument in place refuses with
                  MUTATES_INPUT
    random        a forward that draws torch.rand refuses with RANDOM
    nested random a forward that runs dropout in train mode refuses with
                  RANDOM through a nested op of aten::dropout, which itself
                  decomposes and draws nothing in eval mode
    internal     relu_ on an activation writes no input, so the forward
                  replays and gives the bits of eager
    global        a forward that reads a module global replays while the
                  script rebinds its loop variables, and a rebind of the
                  global it reads makes the next call STALE, with the eager
                  result of the new value
    class         a class attribute that the forward reads makes the next
                  call STALE when it changes, through the type watch
    closure       a forward that reads a list from a closure cell refuses with
                  a ReplayContractError that names the cell
    foreign       a forward that reads an attribute of a foreign object, which
                  no watch sees.  A change of it reaches a divergent follow
                  within every calls, and each result after the divergence is
                  the eager result
    eager after   when each follow diverges, the third divergence in a row
                  sets the module eager for the rest of the session
    number        a forward with Python numbers (x * 2.5 + 1 > 0.5) replays,
                  and gives the bits of eager: the replay builds each wrapped
                  number from its scalar slot
    foreign number
                  a Python number of a foreign object.  The guard of the Vigil
                  reads no value of a data slot, so the Vigil keeps its region
                  when the number changes, and each new plan holds the old
                  number.  A follow sees the change within every calls, each
                  result after it is eager, and the third divergence in a row
                  sets the module eager
    schedule    ReplayFollow(first=2, every=4) follows the calls 0, 1, 4, 8,
                  and the session counts each follow.  ReplayFollow refuses 0

Each case runs in a child process with one intra-op thread and one inter-op
thread, so the replay and the eager forward run the same kernels in the same
order.

Usage:
    python test_region_follow.py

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
from crucible_native import CrucibleNative, ReplayContractError, ReplayFollow, ReplayOutcome

def done(ctx):
    return ctx.replay_outcomes[ReplayOutcome.DONE]

def stale(ctx):
    return ctx.replay_outcomes[ReplayOutcome.STALE]

def wrap_and_verify(ctx, model, inputs, follow=ReplayFollow()):
    # The calls until the Vigil replays, then the verify that prepares the
    # plan, then its first follows, so the next call is a replay.
    ctx.enable_region_replay(model, follow)
    for _ in range(64):
        with torch.no_grad():
            model(inputs)
        ctx.flush()
        if ctx.is_compiled():
            break
    for _ in range(1 + follow.first):
        with torch.no_grad():
            model(inputs)
    return ctx.is_compiled()

def refusal_of(ctx, model, inputs):
    # The ReplayContractError of the first prepare, or None after 64 calls.
    ctx.enable_region_replay(model)
    for _ in range(64):
        try:
            with torch.no_grad():
                model(inputs)
        except ReplayContractError as error:
            return error
        ctx.flush()
    return None

class Linear(nn.Module):
    def __init__(self):
        super().__init__()
        self.lin = nn.Linear(16, 16)
"""

REFUSAL = PRELUDE + """
class Net(Linear):
    def forward(self, x):
{body}

model = Net().eval()
inputs = torch.randn(8, 16)
with CrucibleNative() as ctx:
    error = refusal_of(ctx, model, inputs)
    text = str(error)
    print(f"the prepare refuses: {{error is not None and '{outcome}' in text and '{op}' in text}}", flush=True)
    print(f"no replay ran: {{done(ctx) == 0}}", flush=True)
print("the child ended", flush=True)
"""

INTERNAL = PRELUDE + """
class Net(Linear):
    def forward(self, x):
        y = self.lin(x)
        y.relu_()
        return y

model = Net().eval()
inputs = torch.randn(8, 16)
with torch.no_grad():
    eager = model(inputs)
with CrucibleNative() as ctx:
    print(f"the session replays: {wrap_and_verify(ctx, model, inputs)}", flush=True)
    before = done(ctx)
    with torch.no_grad():
        replayed = model(inputs)
    print(f"the outcome is DONE: {done(ctx) == before + 1}", flush=True)
    with ctx.unrecorded():
        print(f"the replay gives the bits of eager: {torch.equal(replayed, eager)}", flush=True)
print("the child ended", flush=True)
"""

GLOBAL = PRELUDE + """
USE_RELU = True

class Net(Linear):
    def forward(self, x):
        return self.lin(x).relu() if USE_RELU else self.lin(x).sigmoid()

model = Net().eval()
inputs = torch.randn(8, 16)
with CrucibleNative() as ctx:
    wrap_and_verify(ctx, model, inputs)
    before = done(ctx)
    # A loop of the script rebinds step and out, globals that the forward
    # does not read, so each call replays.
    for step in range(4):
        with torch.no_grad():
            out = model(inputs)
    print(f"the loop variables leave the plan live: {done(ctx) == before + 4}", flush=True)
    USE_RELU = False
    stale_before = stale(ctx)
    with torch.no_grad():
        flipped = model(inputs)
    print(f"the rebound global is STALE: {stale(ctx) == stale_before + 1}", flush=True)
    with ctx.unrecorded(), torch.no_grad():
        eager = model.lin(inputs).sigmoid()
        print(f"the call gives the eager result: {torch.equal(flipped, eager)}", flush=True)
print("the child ended", flush=True)
"""

CLASS = PRELUDE + """
class Net(Linear):
    use_relu = True

    def forward(self, x):
        return self.lin(x).relu() if self.use_relu else self.lin(x).sigmoid()

model = Net().eval()
inputs = torch.randn(8, 16)
with CrucibleNative() as ctx:
    wrap_and_verify(ctx, model, inputs)
    Net.use_relu = False
    stale_before = stale(ctx)
    with torch.no_grad():
        changed = model(inputs)
    print(f"the changed class attribute is STALE: {stale(ctx) == stale_before + 1}", flush=True)
    with ctx.unrecorded(), torch.no_grad():
        eager = model.lin(inputs).sigmoid()
        print(f"the call gives the eager result: {torch.equal(changed, eager)}", flush=True)
print("the child ended", flush=True)
"""

CLOSURE = PRELUDE + """
def make(state):
    class Closed(Linear):
        def forward(self, x):
            return self.lin(x) * state[0]
    return Closed

model = make([2.0])().eval()
inputs = torch.randn(8, 16)
with CrucibleNative() as ctx:
    error = refusal_of(ctx, model, inputs)
    text = str(error)
    print(f"the prepare refuses: {error is not None and repr('state') in text}", flush=True)
    print(f"no replay ran: {done(ctx) == 0}", flush=True)
print("the child ended", flush=True)
"""

FOREIGN = PRELUDE + """
class Holder:
    pass

holder = Holder()
holder.use_relu = True

class Net(Linear):
    def forward(self, x):
        return self.lin(x).relu() if holder.use_relu else self.lin(x).sigmoid()

model = Net().eval()
inputs = torch.randn(8, 16)
follow = ReplayFollow(first=2, every=4)
with CrucibleNative() as ctx:
    wrap_and_verify(ctx, model, inputs, follow)
    holder.use_relu = False
    with ctx.unrecorded(), torch.no_grad():
        eager = model.lin(inputs).sigmoid()
    seen_at = None
    is_each_eager_after = True
    for call in range(64):
        divergences = ctx.replay_counts()["follow_divergences"]
        with torch.no_grad():
            result = model(inputs)
        if seen_at is None and ctx.replay_counts()["follow_divergences"] > divergences:
            seen_at = call
        elif seen_at is not None:
            with ctx.unrecorded():
                is_each_eager_after = is_each_eager_after and torch.equal(result, eager)
    print(f"a follow sees the change within every calls: {seen_at is not None and seen_at < follow.every}",
          flush=True)
    print(f"each result after the divergence is eager: {is_each_eager_after}", flush=True)
print("the child ended", flush=True)
"""

NUMBER = PRELUDE + """
class Net(Linear):
    def forward(self, x):
        return (self.lin(x) * 2.5 + 1) > 0.5

model = Net().eval()
inputs = torch.randn(8, 16)
with torch.no_grad():
    eager = model(inputs)
with CrucibleNative() as ctx:
    print(f"the session replays: {wrap_and_verify(ctx, model, inputs)}", flush=True)
    before = done(ctx)
    with torch.no_grad():
        replayed = model(inputs)
    print(f"the outcome is DONE: {done(ctx) == before + 1}", flush=True)
    with ctx.unrecorded():
        print(f"the replay gives the bits of eager: {torch.equal(replayed, eager)}", flush=True)
print("the child ended", flush=True)
"""

# A Python number of a foreign object.  The guard of the Vigil reads the tag of
# a data slot but not its value, so the Vigil keeps its region when the number
# changes, and each plan holds the recorded number.  Each follow diverges.
FOREIGN_NUMBER = PRELUDE + """
class Holder:
    pass

holder = Holder()
holder.scale = 2.0

class Net(Linear):
    def forward(self, x):
        return self.lin(x) * holder.scale

model = Net().eval()
inputs = torch.randn(8, 16)
follow = ReplayFollow(first=2, every=4)
with CrucibleNative() as ctx:
    wrap_and_verify(ctx, model, inputs, follow)
    holder.scale = 3.0
    with ctx.unrecorded(), torch.no_grad():
        eager = model.lin(inputs) * 3.0
    seen_at = None
    is_each_eager_after = True
    for call in range(64):
        divergences = ctx.replay_counts()["follow_divergences"]
        with torch.no_grad():
            result = model(inputs)
        if seen_at is None and ctx.replay_counts()["follow_divergences"] > divergences:
            seen_at = call
        elif seen_at is not None:
            with ctx.unrecorded():
                is_each_eager_after = is_each_eager_after and torch.equal(result, eager)
    print(f"a follow sees the change within every calls: {seen_at is not None and seen_at < follow.every}",
          flush=True)
    print(f"each result after the divergence is eager: {is_each_eager_after}", flush=True)
    print(f"the module runs eagerly after three divergences: {ctx.replay_counts()['follow_divergences'] == 3}",
          flush=True)
print("the child ended", flush=True)
"""

# A follow that diverges in each call, as when a replay gives other bits than
# the eager forward with each prepare.  same_bits of crucible_native gives
# False here, so each follow diverges.
EAGER_AFTER = PRELUDE + """
import crucible_native

model = Linear().lin.eval()
inputs = torch.randn(8, 16)
follow = ReplayFollow(first=1, every=1)
with CrucibleNative() as ctx:
    wrap_and_verify(ctx, model, inputs, follow)
    crucible_native.same_bits = lambda left, right: False
    for _ in range(32):
        with torch.no_grad():
            model(inputs)
    counts = ctx.replay_counts()
    before = done(ctx)
    for _ in range(8):
        with torch.no_grad():
            model(inputs)
    print(f"three divergences in a row: {counts['follow_divergences'] == 3}", flush=True)
    print(f"the module then runs eagerly: {done(ctx) == before and ctx.replay_counts() == counts}", flush=True)
print("the child ended", flush=True)
"""

SCHEDULE = PRELUDE + """
follow = ReplayFollow(first=2, every=4)
calls = [call for call in range(10) if follow.is_follow(call)]
print(f"the schedule follows 0, 1, 4 and 8: {calls == [0, 1, 4, 8]}", flush=True)
refused = 0
for first, every in ((0, 4), (2, 0)):
    try:
        ReplayFollow(first=first, every=every)
    except ValueError:
        refused += 1
print(f"ReplayFollow refuses 0: {refused == 2}", flush=True)
model = Linear().lin.eval()
inputs = torch.randn(8, 16)
with CrucibleNative() as ctx:
    wrap_and_verify(ctx, model, inputs, follow)
    for _ in range(7):
        with torch.no_grad():
            model(inputs)
    counts = ctx.replay_counts()
    print(f"the session counts each follow: {counts['follow_calls'] == 4 and counts['follow_divergences'] == 0}",
          flush=True)
print("the child ended", flush=True)
"""

CASES = {
    "host branch": (REFUSAL.format(body="        return self.lin(x).relu() if x.sum() > 0 else self.lin(x)",
                                   outcome="HOST_READ", op="aten::"),
                    ("the prepare refuses: True", "no replay ran: True")),
    "item": (REFUSAL.format(body="        return self.lin(x) * x.mean().item()", outcome="HOST_READ",
                            op="aten::"),
             ("the prepare refuses: True", "no replay ran: True")),
    "mutates": (REFUSAL.format(body="        x.add_(1.0)\n        return self.lin(x)", outcome="MUTATES_INPUT",
                               op="aten::add_"),
                ("the prepare refuses: True", "no replay ran: True")),
    "random": (REFUSAL.format(body="        return self.lin(x) + torch.rand(16)", outcome="RANDOM",
                              op="aten::rand"),
               ("the prepare refuses: True", "no replay ran: True")),
    "nested random": (REFUSAL.format(body="        return nn.functional.dropout(self.lin(x), 0.5, True)",
                                     outcome="RANDOM", op="aten::"),
                      ("the prepare refuses: True", "no replay ran: True")),
    "internal": (INTERNAL, ("the session replays: True", "the outcome is DONE: True",
                            "the replay gives the bits of eager: True")),
    "global": (GLOBAL, ("the loop variables leave the plan live: True", "the rebound global is STALE: True",
                        "the call gives the eager result: True")),
    "class": (CLASS, ("the changed class attribute is STALE: True", "the call gives the eager result: True")),
    "closure": (CLOSURE, ("the prepare refuses: True", "no replay ran: True")),
    "foreign": (FOREIGN, ("a follow sees the change within every calls: True",
                          "each result after the divergence is eager: True")),
    "eager after": (EAGER_AFTER, ("three divergences in a row: True", "the module then runs eagerly: True")),
    "number": (NUMBER, ("the session replays: True", "the outcome is DONE: True",
                        "the replay gives the bits of eager: True")),
    "foreign number": (FOREIGN_NUMBER, ("a follow sees the change within every calls: True",
                                        "each result after the divergence is eager: True",
                                        "the module runs eagerly after three divergences: True")),
    "schedule": (SCHEDULE, ("the schedule follows 0, 1, 4 and 8: True", "ReplayFollow refuses 0: True",
                            "the session counts each follow: True")),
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
    print("test_region_follow: each check passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())

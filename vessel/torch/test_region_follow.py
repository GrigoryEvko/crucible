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
    module attribute
                  a forward that reads an attribute of a module object
                  (config.use_relu) makes the next call STALE at each change
                  of the attribute, with the eager result of the new value
    helper        a forward that calls a function of another module through a
                  global name makes the next call STALE at each change of a
                  global of that module that the function reads
    defaults      new defaults of the forward make the next call STALE,
                  through the function watch
    class twice   a class attribute that changes two times makes a call STALE
                  each time
    type dict     the same for an attribute that the forward reads through
                  vars() of the class and that setattr changes, which give
                  the class no version tag: the watch of each prepare gives it
                  one, so the type watch sees each change
    stale follow  a write to a watched dict that a follow meets counts as
                  STALE and verifies, so the follows go on with a new plan
    batch norm    batch_norm in training mode on the buffers of the module
                  writes the running statistics through native_batch_norm,
                  whose schema states no write, so the prepare refuses with
                  MUTATES_INPUT
    batch norm eval
                  a BatchNorm1d in eval mode writes no statistics, so it
                  replays with the bits of eager
    list write    _foreach_add_ on a list that holds a parameter refuses with
                  MUTATES_INPUT: the scan aligns the tensors of a list with
                  the inputs of the record
    arguments     a Python number as an argument of the forward never replays:
                  a call with a number, by position or by keyword, runs
                  eagerly with that number, and a call with the default
                  replays again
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

# A Python state that a forward reads beside its module and its class, whose
# change makes the next call STALE.  {setup} builds the state, a choice of 0,
# 1 or 2, and choice(), which reads it.  {change} adds 1 to it, and the
# forward runs relu, sigmoid or tanh by it (activate).  The new op changes the
# region, so after each change the loop runs calls until the session replays
# again, and the next change then meets a plan.  Each change gives a region
# that the Vigil has not seen.
STATE_CHANGE = PRELUDE + """
import types

def activate(y, choice):
    return y.relu() if choice == 0 else (y.sigmoid() if choice == 1 else y.tanh())
{setup}

model = Net().eval()
inputs = torch.randn(8, 16)
with CrucibleNative() as ctx:
    wrap_and_verify(ctx, model, inputs)
    is_each_stale = True
    is_each_eager = True
    is_each_replayed = True
    for _ in range(2):
        {change}
        stale_before = stale(ctx)
        with torch.no_grad():
            changed = model(inputs)
        is_each_stale = is_each_stale and stale(ctx) == stale_before + 1
        with ctx.unrecorded(), torch.no_grad():
            plain = model.lin(inputs)
            is_each_eager = is_each_eager and torch.equal(changed, activate(plain, choice()))
        done_before = done(ctx)
        for _ in range(64):
            with torch.no_grad():
                model(inputs)
            ctx.flush()
            if done(ctx) > done_before:
                break
        is_each_replayed = is_each_replayed and done(ctx) > done_before
    print(f"each change is STALE: {{is_each_stale}}", flush=True)
    print(f"each call after a change gives the eager result of the state: {{is_each_eager}}", flush=True)
    print(f"the session replays again after each change: {{is_each_replayed}}", flush=True)
print("the child ended", flush=True)
"""

STATE_CHANGE_LINES = ("each change is STALE: True", "each call after a change gives the eager result of the state: True",
                      "the session replays again after each change: True")

MODULE_ATTRIBUTE = STATE_CHANGE.format(setup='''
config = types.ModuleType("config")
config.choice = 0

def choice():
    return config.choice

class Net(Linear):
    def forward(self, x):
        return activate(self.lin(x), config.choice)
''', change="config.choice += 1")

# The helper is a function of another module, and the forward calls it
# through a global name: the walk follows the globals of the helper.
HELPER = STATE_CHANGE.format(setup='''
helpers = types.ModuleType("helpers")
exec("CHOICE = 0\\ndef act(y, activate):\\n    return activate(y, CHOICE)\\n", vars(helpers))
act = helpers.act

def choice():
    return helpers.CHOICE

class Net(Linear):
    def forward(self, x):
        return act(self.lin(x), activate)
''', change="helpers.CHOICE += 1")

DEFAULTS = STATE_CHANGE.format(setup='''
class Net(Linear):
    def forward(self, x, choice=0):
        return activate(self.lin(x), choice)

def choice():
    return Net.forward.__defaults__[0]
''', change="Net.forward.__defaults__ = (Net.forward.__defaults__[0] + 1,)")

CLASS_TWICE = STATE_CHANGE.format(setup='''
class Net(Linear):
    choice = 0

    def forward(self, x):
        return activate(self.lin(x), self.choice)

def choice():
    return Net.choice
''', change="Net.choice += 1")

# A class whose attribute the forward reads through the __dict__ of the class,
# and that the change writes through setattr.  Neither gives the class a
# version tag, and CPython calls a type watcher only for a type with a tag.
# Each prepare watches each type again, and PyType_Watch gives the type a tag,
# so the type watch sees each change.
TYPE_DICT = STATE_CHANGE.format(setup='''
class Flags:
    choice = 0

def choice():
    return vars(Flags)["choice"]

class Net(Linear):
    def forward(self, x):
        return activate(self.lin(x), vars(Flags)["choice"])
''', change='setattr(Flags, "choice", vars(Flags)["choice"] + 1)')

# A write to a watched dict that a follow meets.  Each call is a follow
# (every=1), so the replay of the next call after the write gives STALE in a
# follow.  The call counts the outcome and verifies, so the follows go on
# with a new plan.
STALE_FOLLOW = PRELUDE + """
class Net(Linear):
    def forward(self, x):
        return self.lin(x).relu()

model = Net().eval()
inputs = torch.randn(8, 16)
follow = ReplayFollow(first=2, every=1)
with CrucibleNative() as ctx:
    wrap_and_verify(ctx, model, inputs, follow)
    counts = ctx.replay_counts()
    stale_before = stale(ctx)
    model.note = 1
    for _ in range(4):
        with torch.no_grad():
            model(inputs)
    after = ctx.replay_counts()
    print(f"the follow counts the STALE replay: {stale(ctx) == stale_before + 1}", flush=True)
    print(f"the follows go on with a new plan: {after['follow_calls'] - counts['follow_calls'] == 3}", flush=True)
print("the child ended", flush=True)
"""

# A forward that runs batch norm in training mode on the buffers of its
# module.  batch_norm states no write, and its nested op writes the running
# statistics.
BATCH_NORM = PRELUDE + """
class Net(Linear):
    def __init__(self):
        super().__init__()
        self.register_buffer("mean", torch.zeros(16))
        self.register_buffer("var", torch.ones(16))

    def forward(self, x):
        return nn.functional.batch_norm(self.lin(x), self.mean, self.var, training=True)

model = Net().eval()
inputs = torch.randn(8, 16)
with CrucibleNative() as ctx:
    error = refusal_of(ctx, model, inputs)
    text = str(error)
    print(f"the prepare refuses: {error is not None and 'MUTATES_INPUT' in text and 'batch_norm' in text}", flush=True)
    print(f"no replay ran: {done(ctx) == 0}", flush=True)
print("the child ended", flush=True)
"""

# A batch norm of a module in eval mode reads its running statistics and
# writes none, so it replays.
BATCH_NORM_EVAL = PRELUDE + """
class Net(Linear):
    def __init__(self):
        super().__init__()
        self.norm = nn.BatchNorm1d(16)

    def forward(self, x):
        return self.norm(self.lin(x))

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

# A Python number as an argument of the forward.  The plan comes from calls of
# tensors only, with the default scale.  A call with a number, by position or
# by keyword, runs eagerly with that number, and a later call with the
# default replays again.
ARGUMENTS = PRELUDE + """
class Net(Linear):
    def forward(self, x, scale=0.5):
        return self.lin(x) * scale

model = Net().eval()
inputs = torch.randn(8, 16)
with CrucibleNative() as ctx:
    print(f"the session replays: {wrap_and_verify(ctx, model, inputs)}", flush=True)
    before = done(ctx)
    with torch.no_grad():
        by_position = model(inputs, 0.7)
        by_keyword = model(inputs, scale=0.9)
    print(f"no call with a number replays: {done(ctx) == before}", flush=True)
    with torch.no_grad():
        with_default = model(inputs)
    print(f"the default call replays: {done(ctx) == before + 1}", flush=True)
    with ctx.unrecorded(), torch.no_grad():
        plain = model.lin(inputs)
        is_each_eager = (torch.equal(by_position, plain * 0.7) and torch.equal(by_keyword, plain * 0.9)
                         and torch.equal(with_default, plain * 0.5))
    print(f"each call gives the result of its number: {is_each_eager}", flush=True)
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
    "module attribute": (MODULE_ATTRIBUTE, STATE_CHANGE_LINES),
    "helper": (HELPER, STATE_CHANGE_LINES),
    "defaults": (DEFAULTS, STATE_CHANGE_LINES),
    "class twice": (CLASS_TWICE, STATE_CHANGE_LINES),
    "type dict": (TYPE_DICT, STATE_CHANGE_LINES),
    "stale follow": (STALE_FOLLOW, ("the follow counts the STALE replay: True",
                                    "the follows go on with a new plan: True")),
    "batch norm eval": (BATCH_NORM_EVAL, ("the session replays: True", "the outcome is DONE: True",
                                          "the replay gives the bits of eager: True")),
    "batch norm": (BATCH_NORM, ("the prepare refuses: True", "no replay ran: True")),
    "list write": (REFUSAL.format(body="        torch._foreach_add_([self.lin.bias], 0.0)\n        return self.lin(x)",
                                  outcome="MUTATES_INPUT", op="aten::_foreach_add_"),
                   ("the prepare refuses: True", "no replay ran: True")),
    "arguments": (ARGUMENTS, ("the session replays: True", "no call with a number replays: True",
                              "the default call replays: True", "each call gives the result of its number: True")),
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

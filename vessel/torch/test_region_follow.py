#!/usr/bin/env python3
"""A region replay refuses what it cannot repeat, watches what a forward reads, and follows a sample of its calls.

A replay runs no Python of the forward, so CrucibleNative.enable_region_replay
closes each road around its contract that it can see, and a sampled follow
covers the rest (ReplayFollow).  A refusal raises no error: each call gives the
eager result, and one warning names the op or the read, and the line of the
program that ran it.

    host branch   a forward that branches on a tensor value (if x.sum() > 0)
                  reads the value on the host, so the prepare refuses its
                  region and names the op
    item         a forward that multiplies by t.item() refuses the same way
    mutates       a forward that adds to its argument in place refuses with
                  MUTATES_INPUT
    random        a forward that draws torch.rand refuses with RANDOM
    nested random a forward that runs dropout in train mode refuses with
                  RANDOM through a nested op of aten::dropout, which itself
                  decomposes and draws nothing in eval mode
    draws         an op that can draw replays when the verified forward drew
                  nothing.  An attention with a dropout refuses, and so does
                  one whose dropout is 0 at first and 0.1 later.  A generator
                  of the caller refuses, because the state of the default
                  generator tells nothing of it, and an op on the meta device
                  refuses, because no record describes its tensors.  A forward
                  that draws and puts the state back refuses through its trace,
                  and without that through the first follow
    internal     relu_ on an activation writes no input, so the forward
                  replays and gives the bits of eager
    global        a forward that reads a module global replays while the
                  script rebinds its loop variables, and a rebind of the
                  global it reads makes the next call STALE, with the eager
                  result of the new value
    class         a class attribute that the forward reads makes the next
                  call STALE when it changes, through the type watch
    closure       a forward that reads a list from a closure cell refuses with
                  the name of the cell
    line of ...   a refusal names the line of an operator, of a call after
                  another call on one line, of an op in a submodule, of a function
                  that code of torch calls back, of a read that runs no op, of a
                  deque and of a write
    foreign       a forward that branches on an attribute of an object that is
                  no module makes the next call STALE at each change of the
                  attribute, with the eager result of the new value
    host read     a forward that reads its argument with tolist(), through
                  numpy, through the DLPack protocol, or with data_ptr() or
                  const_data_ptr() refuses with the name of the read.  Such a
                  read runs no op, so only the trace of the forward sees it
    impure call   a forward that calls random.random() or time.time() refuses
                  the same way
    flag of torch a forward that reads a flag of torch which no part of a plan
                  holds, such as torch.get_num_threads(), refuses with the
                  name of the function.  A flag that torch keeps in a global
                  of Python, such as torch.backends.mha.set_fastpath_enabled,
                  makes the next call STALE when it changes
    hidden ops    a forward that runs ops with the Crucible key excluded, or in
                  CrucibleNative.unrecorded, refuses, because the record holds
                  no such op
    no watcher    a forward that reads a deque of its config object, a list with
                  objects or a module outside of the tree refuses with an error
                  that names the value
    missed code   a forward that makes a function from a text and calls it
                  refuses, because the walk did not reach the code that ran
    computed name a forward that computes a name for getattr replays when the
                  name gives a layer, a buffer, a number or a function, and a
                  change under the name makes the next call STALE.  The same
                  name on a list refuses with the name.  A computed key of
                  vars(), of __dict__ or of globals() refuses when a list is
                  in a namespace of the walk
    recorder      the recorder of these names stands in builtins only during
                  the traced forward of a model that computes a name.  The
                  originals are back after a forward, an exception and a
                  refusal, and after two threads that want the place.  A
                  function of another tool stays.  The recorder gives each
                  result and each error of the original, and holds no object
    replays       a config object whose list the forward does not read, a list
                  of the script with the name of an attribute, a function with
                  a memo, a named tuple, an enumeration, a function of
                  TorchScript, a call of super() and a global that an earlier
                  call set replay
    write         a forward that changes a global, a class attribute, a global
                  of another module, a closure variable or an entry of a
                  global dict refuses, because a replay does not run the write
                  The new class and the new __dict__ of an object refuse too
    unseen state  a forward refuses that reads a state which no watch sees: the
                  recursion limit, a setting of numpy, the context of decimal,
                  a context variable, a flag of torch with an argument, the
                  gradient of a parameter, a container of a library module such
                  as sys.modules, a module under a computed name, and a
                  function of a C extension.  A forward with functions of
                  math, itertools and numpy that read no state replays
    known tensor  a call whose argument is a buffer of the module, a tensor of
                  a global or a tensor of an attribute runs eagerly, because
                  the forward can compare the two by "is"
    setting       a kernel reads the count of the threads and the choice of the
                  attention kernel when it runs.  So a replay after a change
                  gives the bits of the eager forward
    processor     the flush of denormals and the rounding are a mode of the
                  thread.  Python computes numbers in it too, and a plan holds
                  them, so the first call in another mode does not replay.  The
                  mode of another thread changes nothing
    replaced code a call after the program replaced a function of
                  torch.nn.functional or a method of torch.Tensor, or
                  registered a kernel at a key above the one of the CPU, does
                  not replay
    gap           the pins miss a state that the forward reads, because the
                  script tells the walk that no object of a library has one.  A
                  follow sees the change within every calls and logs an error
                  that calls it a defect, and each result after it is the eager
                  result.  A change of the gradient state alone is such a change
                  too
    warning       the first plan of a session writes one warning to the log
    eager after   when each follow diverges, the third divergence in a row
                  refuses the input, and few later calls try again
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
    proof         the first follows run on the inputs of the warm-up, and the
                  first call with other input bytes is a follow too.  Before
                  it, a call with the bytes of the warm-up replays, and after
                  it, each input replays
    wrong plan    a plan that holds the two arguments in the wrong order passes
                  the follows on equal arguments.  The first call with other
                  bytes finds it, and the caller gets the eager result
    follow after ops of the script
                  ops of the script between two forwards leave the region of the
                  Vigil as it is.  A forward in grad mode has no exit, so the
                  next call can belong to its iteration: it runs eagerly and
                  keeps the plan.  The call after it is a follow with no
                  divergence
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
    number of a config
                  a Python number that a forward reads from a global object, a
                  dataclass, a dict, a dict in a dict, a config object that a
                  new one replaces, a global dict, an object in a closure
                  cell, an attribute of a parameter, an attribute of a function
                  or a module that only the forward imports.
                  A change makes the next call STALE, and each of the
                  300 calls after it gives the eager result of the new number.
                  The guard of the Vigil reads no value of a data slot, so the
                  Vigil keeps its region.  The plan takes the numbers of the
                  verified forward and not those of the recording, so the
                  module replays the new number and no follow diverges
    compare       the same 300 calls for a change that fires no watcher: a
                  closure variable that other code binds through nonlocal, a
                  new __dict__ or a new class of a config object or of a
                  submodule.  A new default element type of torch gives
                  DISPATCH_STATE
    thread        a change from another thread makes the next call STALE.  A
                  forward that starts a thread refuses, also when the thread
                  reads a plain number: the trace hears its own thread only,
                  so it cannot tell that number from a fact of a tensor.  A
                  forward that asks a serving thread through a queue refuses
                  too
    schedule    ReplayFollow(first=2, every=4) follows the calls 0, 1, 4, 8,
                  and the session counts each follow.  ReplayFollow refuses 0

Each case runs in a child process with one intra-op thread and one inter-op
thread, so the replay and the eager forward run the same kernels in the same
order.

Usage:
    python test_region_follow.py
    python test_region_follow.py --part K/N    each case whose position modulo N is K

Exit 0 when each check passes, 1 otherwise.
"""

from __future__ import annotations

import sys

from child_runner import judge_children

PRELUDE = """
import collections
import sys
sys.path.insert(0, sys.argv[1])
import torch
import torch.nn as nn
torch.set_num_threads(1)
torch.set_num_interop_threads(1)
torch.manual_seed(42)
import logging
import re
from crucible_native import CrucibleNative, ReplayFollow, ReplayOutcome

class Records(logging.Handler):
    def __init__(self):
        super().__init__()
        self.found = []

    def emit(self, record):
        self.found.append((record.levelname, record.getMessage()))

records = Records()
logging.getLogger("crucible_native").addHandler(records)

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
    # A forward that computes a name for getattr takes one more call before
    # its plan, for the walk of the names that the recorder learned.
    for _ in range(4):
        with torch.no_grad():
            model(inputs)
        if ctx.prepare_outcomes[ReplayOutcome.DONE] > 0:
            break
    for _ in range(follow.first):
        with torch.no_grad():
            model(inputs)
    return ctx.is_compiled()

def refusal_of(ctx, model, inputs):
    # The text of the refusal of the first prepare, or None after 64 calls.
    # No call raises an error.
    ctx.enable_region_replay(model)
    for _ in range(64):
        with torch.no_grad():
            model(inputs)
        if ctx.replay_refusal is not None:
            return ctx.replay_refusal
        ctx.flush()
    return None

def is_reported(text):
    # The refusal ends with a line of the program, and one warning holds it.
    warnings = [found for level, found in records.found if level == "WARNING" and "like this one, with" in found]
    return re.search(r", at .+ \\(.+:\\d+\\)$", str(text)) is not None and len(warnings) == 1 and text in warnings[0]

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
    text = str(refusal_of(ctx, model, inputs))
    print(f"the prepare refuses: {{'{outcome}' in text and '{op}' in text and is_reported(text)}} {{text}}", flush=True)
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

model = make(collections.deque([2.0]))().eval()
inputs = torch.randn(8, 16)
with CrucibleNative() as ctx:
    text = str(refusal_of(ctx, model, inputs))
    print(f"the prepare refuses: {repr('state') in text and is_reported(text)} {text}", flush=True)
    print(f"no replay ran: {done(ctx) == 0}", flush=True)
print("the child ended", flush=True)
"""

# The refusal of what only the trace of the forward and the walk of its state
# see.  {setup} builds the state, {body} is the forward, and {text} stands in
# the reason.
STATE_REFUSAL = PRELUDE + """
import dataclasses
import random
import time
import numpy

class Net(Linear):
    def __init__(self, config=None):
        super().__init__()
        self.config = config

    def forward(self, x):
{body}

{setup}
inputs = torch.randn(8, 16)
with CrucibleNative() as ctx:
    reason = str(refusal_of(ctx, model.eval(), inputs))
    print(f"the wrap refuses: {{{text!r} in reason and is_reported(reason)}} {{reason}}", flush=True)
    print(f"no replay ran: {{done(ctx) == 0}}", flush=True)
    with torch.no_grad():
        model(inputs)
    print(f"the next call runs eagerly: {{done(ctx) == 0}}", flush=True)
print("the child ended", flush=True)
"""

STATE_REFUSAL_LINES = ("the wrap refuses: True", "no replay ran: True", "the next call runs eagerly: True")


def state_refusal(body: str, text: str, setup: str = "model = Net()") -> tuple[str, tuple[str, ...]]:
    """The case of a forward with a body that the wrap must refuse with a text in its reason."""
    lines = "".join(f"        {line}\n" for line in body.splitlines())
    return STATE_REFUSAL.format(body=lines, text=text, setup=setup), STATE_REFUSAL_LINES


# A refusal gives the eager result of the call that found it, and it names the
# line of the program that ran the op, the read or the write.  The line of an
# op is right after a call of a function of the program on the same line, and
# for an operator, which is no call.  The line is {offset} lines below the first
# line of {owner}.
REFUSED_LINE = PRELUDE + """
def double(x):
    y = x * 2.0
    return y

def branch(x):
    y = x + 1.0
    return y * (3.0 if y.sum() > 0 else 2.0)

class Inner(nn.Module):
    def forward(self, x):
        y = x + 1.0
        return y * (3.0 if y.sum() > 0 else 2.0)

class Net(Linear):
    def __init__(self):
        super().__init__()
        self.inner = Inner()
        self.sizes = collections.deque([2.0])
        self.calls = 0

    def forward(self, x):
        y = self.lin(x)
{body}
        return y

model = Net().eval()
inputs = torch.randn(8, 16)
with torch.no_grad():
    eager = model(inputs)
with CrucibleNative() as ctx:
    ctx.enable_region_replay(model)
    is_each_eager = True
    for _ in range(64):
        with torch.no_grad():
            result = model(inputs)
        with ctx.unrecorded():
            is_each_eager = is_each_eager and torch.equal(result, eager)
        if ctx.replay_refusal is not None:
            break
        ctx.flush()
    text = str(ctx.replay_refusal)
    line = {owner}.__code__.co_firstlineno + {offset}
    print(f"the reason names the line: {{text.endswith(f', at {owner} (<string>:{{line}})')}} {{line}} {{text}}", flush=True)
    print(f"one warning holds it: {{is_reported(text)}}", flush=True)
    print(f"each call gives the eager result: {{is_each_eager}}", flush=True)
print("the child ended", flush=True)
"""


def refused_line(body: str, offset: int, owner: str = "Net.forward") -> tuple[str, tuple[str, ...]]:
    """The case of a forward that the wrap refuses at a line, offset lines below the first line of owner."""
    lines = "\n".join(f"        {line}" for line in body.splitlines())
    return REFUSED_LINE.format(body=lines, offset=offset, owner=owner), (
        "the reason names the line: True", "one warning holds it: True", "each call gives the eager result: True")


# A forward that the wrap must not refuse, although a value with no watcher is
# near it.
STATE_REPLAY = PRELUDE + """
import functools
import types

class Net(Linear):
    def __init__(self, config=None):
        super().__init__()
        self.config = config

    def forward(self, x):
{body}

{setup}
inputs = torch.randn(8, 16)
with CrucibleNative() as ctx:
    print(f"the session replays: {{wrap_and_verify(ctx, model.eval(), inputs)}}", flush=True)
    before = done(ctx)
    with torch.no_grad():
        model(inputs)
    print(f"the outcome is DONE: {{done(ctx) == before + 1}}", flush=True)
print("the child ended", flush=True)
"""


def state_replay(body: str, setup: str) -> tuple[str, tuple[str, ...]]:
    """The case of a forward with a body that the wrap must replay."""
    lines = "".join(f"        {line}\n" for line in body.splitlines())
    return STATE_REPLAY.format(body=lines, setup=setup), ("the session replays: True", "the outcome is DONE: True")


# A module that the interpreter holds under a name of the program.
MODULE_SETUP = """import importlib
import types
settings = types.ModuleType('settings')
settings.scale = 2.0
sys.modules['settings'] = settings
model = Net('settings')"""

# A call can pass a tensor that the forward knows by a name.  The forward
# compares the two by "is", which runs no op.  {read} is the tensor in the
# forward, and {given} the same tensor in the script.  The arguments of the
# warm-up are other tensors.  A first call with other bytes proves the plan, so
# no follow stands between the plan and the known tensor.
KNOWN_TENSOR = PRELUDE + """
EMPTY = torch.zeros(8, 16)

class Net(Linear):
    def __init__(self):
        super().__init__()
        self.register_buffer("table", torch.ones(8, 16))
        self.empty = torch.zeros(8, 16)

    def forward(self, x):
        y = self.lin(x).relu()
        return y * 3.0 if x is {read} else y * 2.0

model = Net().eval()
inputs = torch.randn(8, 16)
with CrucibleNative() as ctx:
    print(f"the session replays: {{wrap_and_verify(ctx, model, inputs)}}", flush=True)
    with ctx.unrecorded(), torch.no_grad():
        known, other = (model.lin(tensor).relu() * scale for tensor, scale in (({given}, 3.0), (inputs, 2.0)))
    with torch.no_grad():
        model(inputs + 1.0)
        before = done(ctx)
        model(inputs)
        print(f"the proven plan replays: {{done(ctx) == before + 1}}", flush=True)
        is_each_known = all(torch.equal(model({given}), known) for _ in range(8))
        is_other = torch.equal(model(inputs), other)
    print(f"each call with the known tensor gives the eager result: {{is_each_known}}", flush=True)
    print(f"a call with another tensor gives its own result: {{is_other}}", flush=True)
print("the child ended", flush=True)
"""


def known_tensor_case(read: str, given: str) -> tuple[str, tuple[str, ...]]:
    """The case of a call whose argument is a tensor that the forward knows by a name."""
    return KNOWN_TENSOR.format(read=read, given=given), (
        "the session replays: True", "the proven plan replays: True",
        "each call with the known tensor gives the eager result: True",
        "a call with another tensor gives its own result: True")


# A change in torch between two calls.  A kernel reads a setting such as the
# count of the threads when it runs, so a replay gives the bits of the setting.
# A program can also replace a function of torch or register a kernel, and then
# no plan of before stands.  The script gives {body} and {change}.  The twin is
# the eager forward, and its bits must move, or the case proves nothing.
# {count} looks at the outcomes of eight calls after the change.
TORCH_CHANGE = PRELUDE + """
import copy

class Net(Linear):
    def forward(self, x):
{body}

{before}
model = Net().eval()
twin = copy.deepcopy(model)
inputs = torch.randn({shape})
with CrucibleNative() as ctx, torch.no_grad():
    print(f"the session replays: {{wrap_and_verify(ctx, model, inputs)}}", flush=True)
    model(inputs + 1.0)
    with ctx.unrecorded():
        old = twin(inputs)
    {change}
    with ctx.unrecorded():
        eager = twin(inputs)
    before = done(ctx)
    results = [model(inputs) for _ in range(8)]
    with ctx.unrecorded():
        is_each_eager = all(torch.equal(result, eager) for result in results)
        print(f"the change moves the bits: {{not torch.equal(old, eager)}}", flush=True)
    print(f"each call gives the eager result: {{is_each_eager}}", flush=True)
    print(f"the count of the replays is right: {{{count}}}", flush=True)
print("the child ended", flush=True)
"""


# A kernel for an op that no forward of the cases runs, as the registration that goes.
KERNEL_THAT_GOES = """
def make(name):
    library = torch._C._dispatch_library('IMPL', 'aten', 'AutogradCPU', 'the test', 0)
    library.impl_t_t(name, 'AutogradCPU')
    return library

library = make('relu6')
"""
PYTHON_KERNEL_THAT_GOES = """
def make(name, kernel):
    library = torch.library.Library('aten', 'IMPL')
    library.impl(name, kernel, 'AutogradCPU', allow_override=True)
    return library

library = make('relu6', lambda y: y)
"""


# The definition of an op goes after the prepare, and another library keeps its kernel, so the entry of the op stays.
# Eager then raises an error, and a replay that went on would give a result.
ENDED_OP = PRELUDE + """
definition = torch._C._dispatch_library('DEF', 'crucible_ended', '', 'the test', 0)
definition.def_('same(Tensor x) -> Tensor', '')
kernels = torch._C._dispatch_library('IMPL', 'crucible_ended', 'CPU', 'the test', 0)
kernels.impl_t_t('same', 'CPU')

class Net(Linear):
    def forward(self, x):
        return torch.ops.crucible_ended.same(self.lin(x)) + 1.0

def raises(call, *args):
    try:
        call(*args)
    except RuntimeError:
        return True
    return False

model = Net().eval()
inputs = torch.randn(8, 16)
with CrucibleNative() as ctx, torch.no_grad():
    print(f"the session replays: {wrap_and_verify(ctx, model, inputs)}", flush=True)
    definition.reset()
    before = done(ctx)
    print(f"the call raises an error: {raises(model, inputs)}", flush=True)
    print(f"no replay ran: {done(ctx) == before}", flush=True)
    with ctx.unrecorded():
        print(f"eager raises an error: {raises(torch.ops.crucible_ended.same, inputs)}", flush=True)
print("the child ended", flush=True)
"""


def torch_change(body: str, change: str, replays: int | None, shape: str = "8, 16", before: str = "",
                 moves: bool = True) -> tuple[str, tuple[str, ...]]:
    """The case of a change in torch between two calls of a forward with a body, after some lines before the model.

    replays is the count of the replays of the eight calls after the change.  None stands for a change of the state that
    a plan compares: one call finds it with DISPATCH_STATE, and the background thread decides how soon a new plan answers.
    moves tells whether the change moves the bits of eager.
    """
    lines = "".join(f"        {line}\n" for line in body.splitlines())
    count = ("ctx.replay_outcomes[ReplayOutcome.DISPATCH_STATE] == 1" if replays is None
             else f"done(ctx) - before == {replays}")
    return TORCH_CHANGE.format(body=lines, change=change, count=count, shape=shape, before=before), (
        "the session replays: True", f"the change moves the bits: {moves}", "each call gives the eager result: True",
        "the count of the replays is right: True")


# The two changes of the mode of the processor.  fesetround takes FE_UPWARD, whose number
# depends on the processor.
FLUSH = "torch.set_flush_denormal(True)"
ROUND_UP = ("import ctypes, platform; "
            "ctypes.CDLL(None).fesetround({'x86_64': 0x800, 'aarch64': 0x400000}[platform.machine()])")

ATTENTION = ("heads = self.lin(x).view(1, 2, -1, 16)\n"
             "return nn.functional.scaled_dot_product_attention(heads, heads, heads)")


def gap_source(result: str, eager: str) -> str:
    """The script of a case with a gap: a forward that reads decimal.DefaultContext.prec, which the script then changes.

    The pins refuse such a forward.  So the script makes the gap itself: it tells the walk that no object of a
    library has a state.

    Args:
        result: The result of the forward for x, which reads the state
        eager: The result for inputs after the change, which the script computes with model.lin
    """
    return PRELUDE + GAP.replace("RESULT", result).replace("EAGER", eager)


GAP = """
import decimal
import replay_pins

replay_pins._is_library_state = lambda value, look=type: False

class Net(Linear):
    def forward(self, x):
        return RESULT

model = Net().eval()
inputs = torch.randn(8, 16)
follow = ReplayFollow(first=2, every=4)
with CrucibleNative() as ctx:
    wrap_and_verify(ctx, model, inputs, follow)
    warnings = [text for level, text in records.found if level == "WARNING" and "return replays" in text]
    print(f"the first plan warns one time: {len(warnings) == 1 and 'wrong tensor' in warnings[0]}", flush=True)
    with torch.no_grad():
        model(inputs)
    decimal.DefaultContext.prec = 10
    with ctx.unrecorded(), torch.no_grad():
        eager = EAGER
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
                is_each_eager_after = (is_each_eager_after and torch.equal(result, eager)
                                       and result.requires_grad == eager.requires_grad)
    print(f"a follow sees the change within every calls: {seen_at is not None and seen_at < follow.every}",
          flush=True)
    print(f"each result after the divergence is eager: {is_each_eager_after}", flush=True)
    errors = [text for level, text in records.found if level == "ERROR" and "defect" in text]
    print(f"the follow reports a defect: {len(errors) == 1}", flush=True)
print("the child ended", flush=True)
"""
GAP_LINES = ("the first plan warns one time: True", "a follow sees the change within every calls: True",
             "each result after the divergence is eager: True", "the follow reports a defect: True")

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

FOREIGN = STATE_CHANGE.format(setup='''
class Holder:
    pass

holder = Holder()
holder.choice = 0

def choice():
    return holder.choice

class Net(Linear):
    def forward(self, x):
        return activate(self.lin(x), holder.choice)
''', change="holder.choice += 1")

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

# The first call with other input bytes than the prepare is a follow, and it
# proves the plan.  The calls before it have the bytes of the prepare.
PROOF = PRELUDE + """
class Net(Linear):
    def forward(self, x):
        return self.lin(x).relu()

model = Net().eval()
zeros = torch.zeros(8, 16)
first, second = torch.randn(8, 16), torch.randn(8, 16)
with CrucibleNative() as ctx:
    wrap_and_verify(ctx, model, zeros)
    before, follows = done(ctx), ctx.replay_counts()["follow_calls"]
    with torch.no_grad():
        model(zeros)
        model(torch.zeros(8, 16))
        print(f"the bytes of the prepare replay: {done(ctx) == before + 2}", flush=True)
        model(first)
        unproven = ctx.replay_outcomes[ReplayOutcome.UNPROVEN]
        print(f"the first other bytes are a follow: {unproven == 1 and done(ctx) == before + 2}", flush=True)
        counts = ctx.replay_counts()
        print(f"the follow agrees: {(counts['follow_calls'] - follows, counts['follow_divergences']) == (1, 0)}", flush=True)
        result = model(second)
        model(first)
        print(f"the proven plan replays each input: {done(ctx) == before + 4}", flush=True)
        with ctx.unrecorded():
            print(f"the replay gives the bits of eager: {torch.equal(result, model.lin(second).relu())}", flush=True)
print("the child ended", flush=True)
"""

# A wrong plan: the prepare gets the two arguments of the forward in the wrong
# order.  The two are equal in the warm-up, so its follows see no difference.
WRONG_PLAN = PRELUDE + """
class Net(nn.Module):
    def forward(self, left, right):
        return torch.sub(left * 3.0 + 1.0, right * 2.0 + 1.0).relu()

model = Net().eval()
ones = (torch.ones(8, 16), torch.ones(8, 16))
other = (torch.randn(8, 16), torch.randn(8, 16))
with CrucibleNative() as ctx:
    prepare = ctx._dispatch.replay_prepare
    ctx._dispatch.replay_prepare = lambda handle, pins, args, *rest: prepare(handle, pins, args[::-1], *rest)
    ctx.enable_region_replay(model)
    with torch.no_grad():
        for _ in range(64):
            model(*ones)
            ctx.flush()
            if ctx.is_compiled():
                break
        for _ in range(8):
            model(*ones)
        before = ctx.replay_counts()["follow_divergences"]
        print(f"the follows on the warm-up see nothing: {before == 0 and done(ctx) > 0}", flush=True)
        result = model(*other)
        with ctx.unrecorded():
            eager = torch.sub(other[0] * 3.0 + 1.0, other[1] * 2.0 + 1.0).relu()
            print(f"the first other input gives the eager result: {torch.equal(result, eager)}", flush=True)
    after = ctx.replay_counts()["follow_divergences"]
    print(f"the follow finds the wrong plan: {after == 1}", flush=True)
print("the child ended", flush=True)
"""

# An attention draws nothing while its dropout is 0, so it replays.  The dropout
# is a number of the module, and the module gives it another value later.  The
# plan is then stale, and the next prepare refuses the op that draws.  Each call
# gives the numbers that a forward outside of a session draws from its seed.
LATER_DROPOUT = PRELUDE + """
class Net(Linear):
    def __init__(self):
        super().__init__()
        self.dropout = 0.0

    def forward(self, x):
        y = self.lin(x).view(1, 1, 8, 16)
        return nn.functional.scaled_dot_product_attention(y, y, y, dropout_p=self.dropout)

def call_seeded(seed):
    torch.manual_seed(seed)
    with torch.no_grad():
        return model(inputs)

model = Net().eval()
inputs = torch.randn(8, 16)
with CrucibleNative() as ctx:
    wrap_and_verify(ctx, model, inputs)
    before = done(ctx)
    call_seeded(0)
    print(f"the attention replays with no dropout: {done(ctx) == before + 1}", flush=True)
    model.dropout = 0.1
    replays, stale_before = done(ctx), stale(ctx)
    results = []
    for seed in range(32):
        results.append(call_seeded(seed))
        ctx.flush()
    text = str(ctx.replay_refusal)
    print(f"the new dropout is STALE one time: {stale(ctx) == stale_before + 1}", flush=True)
    print(f"no call after it replays: {done(ctx) == replays}", flush=True)
    print(f"the prepare refuses: {'(RANDOM)' in text and is_reported(text)} {text}", flush=True)
eager = [call_seeded(seed) for seed in range(32)]
print(f"the dropout draws: {not torch.equal(eager[0], eager[1])}", flush=True)
print(f"each call gives the eager draws: {all(map(torch.equal, results, eager))}", flush=True)
print("the child ended", flush=True)
"""

# A forward that draws and then puts the state of the generator back leaves the
# state that it found, so the prepare takes it as a forward that drew nothing.
# The ops of PyTorch draw through a nested op that takes a generator, and the
# prepare refuses that one.  So the op of this case is one of an extension: it
# has the tag of a random op, and the record holds no op under it.  The trace of
# the forward names each Python call of a generator, so this case switches the
# pins off.  Only the first follow is left: its replay draws and does not put
# the state back.
RESTORED_DRAWS = PRELUDE + """
import replay_pins

replay_pins.ReplayPins.refusal_of = lambda *_: None
extension = torch.library.Library("extension", "DEF")
extension.define("drop(Tensor source) -> Tensor", tags=(torch.Tag.nondeterministic_seeded,))

def drop(source):
    with torch._C._ExcludeDispatchKeyGuard(torch._C.DispatchKeySet(torch._C.DispatchKey.Crucible)):
        return torch.native_dropout(source, 0.5, True)[0]

extension.impl("drop", drop, "CPU")

class Net(Linear):
    def forward(self, x):
        state = torch.get_rng_state()
        y = torch.ops.extension.drop(self.lin(x))
        torch.set_rng_state(state)
        return y

model = Net().eval()
inputs = torch.randn(8, 16)
state = torch.get_rng_state()
with torch.no_grad():
    eager = model(inputs)
with CrucibleNative() as ctx:
    results = []
    ctx.enable_region_replay(model)
    for _ in range(64):
        with torch.no_grad():
            results.append(model(inputs))
        if ctx.replay_refusal is not None:
            break
        ctx.flush()
    text = str(ctx.replay_refusal)
    print(f"the prepare sees no draw: {ctx.prepare_outcomes[ReplayOutcome.DONE] == 1}", flush=True)
    print(f"the first follow refuses: {'puts the state of the generator back' in text} {text}", flush=True)
    follows = ctx.replay_counts()
    print(f"no replay answers a call: {(done(ctx), follows['follow_calls']) == (0, 1)}", flush=True)
print(f"each call gives the eager draws: {all(torch.equal(result, eager) for result in results)}", flush=True)
print(f"the generator keeps its state: {torch.equal(torch.get_rng_state(), state)}", flush=True)
print("the child ended", flush=True)
"""

# Ops of the script right before a follow belong to no forward, so the Vigil
# keeps its region.  A forward in grad mode has no exit, so the Vigil diverges at
# an op after it.  The next call can then be the one of a teacher in the same
# iteration, so it runs eagerly with the outcome PHASE and keeps the plan.  The
# call after it is a follow again.
FOLLOW_AFTER_OPS = PRELUDE + """
class Net(Linear):
    def forward(self, x):
        return self.lin(x).relu()

model = Net().eval()
inputs = torch.randn(8, 16)
with CrucibleNative() as ctx:
    wrap_and_verify(ctx, model, inputs, ReplayFollow(first=2, every=1))
    before = ctx.replay_counts()
    with torch.no_grad():
        torch.ones(16).clone().mul_(2.0)
        print(f"the Vigil keeps its region: {ctx.is_compiled()}", flush=True)
        model(inputs)
        with torch.enable_grad():
            model(inputs).exp()
        print(f"the Vigil replays no region: {not ctx.is_compiled()}", flush=True)
        model(inputs)
        print(f"the next call has the outcome PHASE: {ctx.replay_outcomes[ReplayOutcome.PHASE] == 1}", flush=True)
        model(inputs)
    after = ctx.replay_counts()
    print(f"the two other calls are follows: {after['follow_calls'] - before['follow_calls'] == 2}", flush=True)
    print(f"the plan stays: {ctx.prepare_outcomes[ReplayOutcome.DONE] == 1}", flush=True)
    print(f"no follow diverged: {after['follow_divergences'] == 0}", flush=True)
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
    text = str(refusal_of(ctx, model, inputs))
    print(f"the prepare refuses: {'MUTATES_INPUT' in text and 'batch_norm' in text and is_reported(text)} {text}",
          flush=True)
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

# A Python number that a forward reads from {setup}, and that {change} sets from
# 2 to 3.  The schedule of the follow is the preset one, so its next follow is
# far away, and only the watch or the compare of a replay can see the change:
# the next call gives {outcome}.  The guard of the Vigil
# reads the tag of a data slot but not its value, so the Vigil keeps its region
# when the number changes, and the new plan takes the number of the verified
# forward.
NUMBER_CHANGE = PRELUDE + """
import dataclasses
import threading

@dataclasses.dataclass
class Config:
    scale: float = 2.0
    inner: dict = dataclasses.field(default_factory=lambda: {{"scale": 2.0}})

class Holder:
    def __init__(self):
        self.scale = 2.0

{setup}

model = model.eval()
inputs = torch.randn(8, 16)
with CrucibleNative() as ctx:
    wrap_and_verify(ctx, model, inputs)
    before = done(ctx)
    with torch.no_grad():
        model(inputs)
    print(f"the session replays: {{done(ctx) == before + 1}}", flush=True)
    seen_before = ctx.replay_outcomes[ReplayOutcome.{outcome}]
    {change}
    with ctx.unrecorded(), torch.no_grad():
        eager = model.lin(inputs) * 3.0
    wrong = 0
    for call in range(300):
        with torch.no_grad():
            result = model(inputs)
        if call == 0:
            is_seen = ctx.replay_outcomes[ReplayOutcome.{outcome}] == seen_before + 1
            print(f"the change is {outcome}: {{is_seen}}", flush=True)
        with ctx.unrecorded():
            wrong += not torch.equal(result, eager)
    print(f"no call after the change is wrong: {{wrong == 0}} {{wrong}}", flush=True)
    before = done(ctx)
    with torch.no_grad():
        model(inputs)
    print(f"the session replays the new number: {{done(ctx) == before + 1}}", flush=True)
    print(f"no follow diverged: {{ctx.follow_counts['follow_divergences'] == 0}}", flush=True)
print("the child ended", flush=True)
"""


def number_case(setup: str, change: str, outcome: str = "STALE") -> tuple[str, tuple[str, ...]]:
    """The case of a model that setup makes, whose number change sets from 2 to 3, with the outcome of the next call."""
    return (NUMBER_CHANGE.format(setup=setup, change=change, outcome=outcome),
            ("the session replays: True", f"the change is {outcome}: True", "no call after the change is wrong: True",
             "the session replays the new number: True", "no follow diverged: True"))


# A module of the program that only the forward imports.
SETTINGS = ("import types\nsys.modules['settings'] = types.ModuleType('settings')\n"
            "sys.modules['settings'].scale = 2.0")


def number_change(read: str, change: str, state: str = "None", before: str = "", after: str = "",
                  first: str = "pass", outcome: str = "STALE") -> tuple[str, tuple[str, ...]]:
    """The case of a forward that multiplies by the number that read gives, and of a change of that number.

    state is the value of self.config, which the caller of the constructor gives.  before runs before the class of
    the module, and after runs after the model exists.  first is the first statement of the forward.  outcome is the
    outcome of the call after the change.
    """
    setup = (f"{before}\nclass Net(Linear):\n    def __init__(self, config):\n        super().__init__()\n"
             f"        self.config = config\n\n    def forward(self, x):\n        {first}\n"
             f"        return self.lin(x) * {read}\n\nmodel = Net({state})\n{after}")
    return number_case(setup, change, outcome)


CLOSURE_OBJECT = """
def make(held):
    class Net(Linear):
        def forward(self, x):
            return self.lin(x) * held.scale
    return Net()

holder = Holder()
model = make(holder)
"""

CLOSURE_VARIABLE = """
def make():
    scale = 2.0

    class Net(Linear):
        def forward(self, x):
            return self.lin(x) * scale

    def set_scale(value):
        nonlocal scale
        scale = value

    return Net(), set_scale

model, set_scale = make()
"""

# A submodule whose class holds the number, and a class that derives from it.
SUBMODULE = """
class Scaler(nn.Module):
    scale = 2.0

    def forward(self, x):
        return x * self.scale

class Tripled(Scaler):
    scale = 3.0

class Net(Linear):
    def __init__(self):
        super().__init__()
        self.scaler = Scaler()

    def forward(self, x):
        return self.scaler(self.lin(x))

model = Net()
"""

# A model whose forward computes the names of its layers, of a buffer and of a
# number, as the models of timm and transformers do.  Beside them it holds a
# list that no forward reads.  {body} is the forward.
COMPUTED_NAMES = """
class Scaler(nn.Module):
    def __init__(self, scale):
        super().__init__()
        self.scale = scale

    def forward(self, x):
        return x * self.scale

class Net(Linear):
    def __init__(self):
        super().__init__()
        self.feature_info = [dict(channels=16)]
        self.layer_names = ("norm0", "norm1")
        self.norm0, self.norm1 = Scaler(2.0), Scaler(1.0)
        self.kind = "low"
        self.register_buffer("low_scale", torch.tensor(2.0))
        self.low_scaling = 2.0
        self.inner = nn.Sequential(Scaler(2.0))

    def forward(self, x):
        x = self.lin(x)
{body}

model = Net()
"""


def computed_case(body: str, change: str) -> tuple[str, tuple[str, ...]]:
    """The case of a forward that reads an attribute by a computed name, and of a change of the number under it."""
    lines = "".join(f"        {line}\n" for line in body.splitlines())
    return number_case(COMPUTED_NAMES.format(body=lines), change)


# The rules of the recorder in builtins.  places holds, for each install of a
# recorder, whether it took the place and whether builtins then held another
# function than the originals.  So each check that the originals are back has a
# control that they were away.
RECORDER = PRELUDE + """
import builtins
import gc
import threading
import weakref
from replay_pins import NameRecorder

originals = (builtins.getattr, builtins.hasattr)
places = []
take_place = NameRecorder.install

def holds_originals():
    return builtins.getattr is originals[0] and builtins.hasattr is originals[1]

def install(recorder):
    is_installed = take_place(recorder)
    places.append(is_installed and not holds_originals())
    return is_installed

NameRecorder.install = install

class Named(Linear):
    def __init__(self, name):
        super().__init__()
        self.name, self.scale, self.sizes, self.state = name, 2.0, collections.deque([2.0]), {"fails": False}

    def forward(self, x):
        if self.state["fails"]:
            raise ValueError("the forward fails")
        return self.lin(x) * getattr(self, self.name)

class Listed(Named):
    def forward(self, x):
        return self.lin(x) * getattr(self, self.name)[0]

class Plain(Linear):
    scale = 2.0

    def forward(self, x):
        return self.lin(x) * getattr(self, "scale", 1.0)

def plans(ctx):
    return ctx.prepare_outcomes[ReplayOutcome.DONE]

inputs = torch.randn(8, 16)
"""

RECORDER_SESSIONS = RECORDER + """
with CrucibleNative() as ctx:
    wrap_and_verify(ctx, Plain().eval(), inputs)
    print(f"a constant name replays too: {plans(ctx) == 1 and places != [] and all(places)}", flush=True)

with CrucibleNative() as ctx:
    model = Named("scale").eval()
    wrap_and_verify(ctx, model, inputs)
    print(f"a computed name replays: {plans(ctx) == 1 and any(places)}", flush=True)
    print(f"the originals are back after a forward: {holds_originals()}", flush=True)
    places.clear()
    model.state["fails"] = True
    try:
        with torch.no_grad():
            model(inputs)
        text = ""
    except ValueError as error:
        text = str(error)
    print(f"the originals are back after an exception: {holds_originals() and places == [True] and bool(text)}",
          flush=True)

places.clear()
with CrucibleNative() as ctx:
    text = str(refusal_of(ctx, Listed("sizes").eval(), inputs))
    print(f"the refusal names the deque: {'Listed.sizes, a value of the type deque' in text}", flush=True)
    print(f"the originals are back after a refusal: {holds_originals() and any(places)}", flush=True)

# Another thread holds the place, as the trace of a second session does.
is_held, is_done = threading.Event(), threading.Event()

def hold_the_place():
    recorder = NameRecorder()
    recorder.install()
    is_held.set()
    is_done.wait()
    recorder.remove()

holder = threading.Thread(target=hold_the_place)
holder.start()
is_held.wait()
with CrucibleNative() as ctx:
    model = Named("scale").eval()
    wrap_and_verify(ctx, model, inputs)
    counted = ctx.replay_refusals.get("recorder", 0)
    print(f"a taken place gives no plan: {ctx.is_compiled() and plans(ctx) == 0 and counted > 0}", flush=True)
    is_done.set()
    holder.join()
    print(f"the originals are back after both threads: {holds_originals()}", flush=True)
    for _ in range(2):
        with torch.no_grad():
            model(inputs)
    print(f"the free place gives a plan: {plans(ctx) == 1}", flush=True)

def tool(*args):
    return originals[0](*args)

builtins.getattr = tool
with CrucibleNative() as ctx:
    wrap_and_verify(ctx, Named("scale").eval(), inputs)
    is_kept = builtins.getattr is tool and builtins.hasattr is originals[1]
    print(f"the function of another tool stays, with no plan: {is_kept and plans(ctx) == 0}", flush=True)
builtins.getattr = originals[0]
print("the child ended", flush=True)
"""

RECORDER_FUNCTIONS = RECORDER + """
class Thing:
    size = 3

def outcome_of(call):
    try:
        return call()
    except Exception as error:
        return type(error), str(error)

reached, other = Thing(), Thing()
calls = [lambda: getattr(reached, "size"), lambda: getattr(reached, "gone"), lambda: getattr(reached, "gone", 7),
         lambda: getattr(reached), lambda: getattr(reached, 3), lambda: getattr(reached, name="size"),
         lambda: hasattr(reached, "absent"), lambda: hasattr(reached, 3), lambda: getattr(other, "unasked", None)]
expected = [outcome_of(call) for call in calls]
recorder = NameRecorder()
recorder.install()
found = [outcome_of(call) for call in calls]
asked_elsewhere = threading.Thread(target=lambda: getattr(reached, "from_a_thread", None))
asked_elsewhere.start()
asked_elsewhere.join()
print(f"each result and each error is the one of the original: {found == expected and places == [True]}", flush=True)
# The start of the thread asks a lock for names of its own.
is_kept = recorder.names >= {'size', 'gone', 'absent', 'unasked'} and 'from_a_thread' not in recorder.names
print(f"the names of each object that the thread asks stay: {is_kept}", flush=True)
inner = builtins.getattr

def tool(*args):
    return inner(*args)

builtins.getattr = tool
recorder.remove()
print(f"a function over the recorder stays and calls the original: "
      f"{builtins.getattr is tool and builtins.hasattr is originals[1] and getattr(reached, 'size') == 3}", flush=True)
builtins.getattr = originals[0]
trace = weakref.ref(reached)
del reached, calls
gc.collect()
print(f"the recorder holds no object: {trace() is None and recorder.names != set()}", flush=True)
print("the child ended", flush=True)
"""


# The two classes of a config object, with the number in each class.
TWO_CLASSES = "class Low:\n    scale = 2.0\n\nclass High:\n    scale = 3.0"

# A thread that gives the content of a box for each question.
SERVING_THREAD = """
import queue
import threading

asks, answers, box = queue.SimpleQueue(), queue.SimpleQueue(), (2.0,)

def serve():
    while asks.get() is not None:
        answers.put(box[0])

threading.Thread(target=serve, daemon=True).start()
model = Net()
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
    crucible_native.same_bits = lambda left, right, same_bytes=None: False
    before = done(ctx)
    for _ in range(32):
        with torch.no_grad():
            model(inputs)
    # Three divergences refuse the input.  Each try after 2, 4, 8 and 16 calls
    # gives a plan, whose first follow diverges and refuses the input again.
    divergences = ctx.replay_counts()["follow_divergences"]
    print(f"few follows diverge: {3 <= divergences <= 7} {divergences}", flush=True)
    print(f"no call gets a replay: {done(ctx) == before}", flush=True)
    text = str(ctx.replay_refusal)
    print(f"the reason counts the follows: {f'{divergences} follows in a row' in text} {text}", flush=True)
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
    "attention with a dropout": (REFUSAL.format(
        body="        y = self.lin(x).view(1, 1, 8, 16)\n"
             "        return nn.functional.scaled_dot_product_attention(y, y, y, dropout_p=0.5)",
        outcome="RANDOM", op="aten::"), ("the prepare refuses: True", "no replay ran: True")),
    "generator of the caller": (REFUSAL.format(
        body="        return self.lin(x) + torch.rand(16, generator=torch.Generator())",
        outcome="RANDOM", op="aten::rand.generator"), ("the prepare refuses: True", "no replay ran: True")),
    "draw on another device": (REFUSAL.format(
        body="        y = self.lin(x)\n        torch.native_dropout(torch.empty(4, device='meta'), 0.5, True)\n"
             "        return y",
        outcome="ARGUMENT_KIND", op="a tensor that the record cannot describe"),
        ("the prepare refuses: True", "no replay ran: True")),
    "generator of the program": state_refusal(
        "state = torch.get_rng_state()\ny = torch.native_dropout(self.lin(x), 0.5, True)[0]\n"
        "torch.set_rng_state(state)\nreturn y", "torch.Generator.get_state"),
    "later dropout": (LATER_DROPOUT, (
        "the attention replays with no dropout: True", "the new dropout is STALE one time: True",
        "no call after it replays: True", "the prepare refuses: True", "the dropout draws: True",
        "each call gives the eager draws: True")),
    "restored draws": (RESTORED_DRAWS, (
        "the prepare sees no draw: True", "the first follow refuses: True", "no replay answers a call: True",
        "each call gives the eager draws: True", "the generator keeps its state: True")),
    "internal": (INTERNAL, ("the session replays: True", "the outcome is DONE: True",
                            "the replay gives the bits of eager: True")),
    "global": (GLOBAL, ("the loop variables leave the plan live: True", "the rebound global is STALE: True",
                        "the call gives the eager result: True")),
    "class": (CLASS, ("the changed class attribute is STALE: True", "the call gives the eager result: True")),
    "closure": (CLOSURE, ("the prepare refuses: True", "no replay ran: True")),
    "foreign": (FOREIGN, STATE_CHANGE_LINES),
    "host read tolist": state_refusal("return self.lin(x) if x.tolist()[0][0] > 0 else -self.lin(x)",
                                      "Tensor.tolist"),
    "host read numpy": state_refusal("return self.lin(x) * float(numpy.asarray(x)[0, 0])", "Tensor.numpy"),
    "host read data_ptr": state_refusal("return self.lin(x) if x.data_ptr() else -self.lin(x)", "Tensor.data_ptr"),
    "host read const_data_ptr": state_refusal("return self.lin(x) if x.const_data_ptr() else -self.lin(x)",
                                              "Tensor.const_data_ptr"),
    "host read dlpack": state_refusal("return self.lin(x) * float(numpy.from_dlpack(x)[0, 0])",
                                      "Tensor.__dlpack__"),
    "impure random": state_refusal("return self.lin(x) * random.random()", "random.random"),
    "impure time": state_refusal("return self.lin(x) * time.time()", "time.time"),
    "flag of the threads": state_refusal("return self.lin(x) * torch.get_num_threads()", "torch.get_num_threads"),
    "flag behind a function": state_refusal(
        "return self.lin(x) * (3.0 if torch.are_deterministic_algorithms_enabled() else 2.0)",
        "torch._C._get_deterministic_algorithms"),
    "excluded key": state_refusal(
        "x = self.lin(x)\nkeys = torch._C.DispatchKeySet(torch._C.DispatchKey.Crucible)\n"
        "with torch._C._ExcludeDispatchKeyGuard(keys):\n    x.mul_(2.0)\nreturn x + 1.0",
        "torch._C._ExcludeDispatchKeyGuard"),
    "unrecorded body": state_refusal(
        "x = self.lin(x)\nwith ctx.unrecorded():\n    x.mul_(2.0)\nreturn x + 1.0", "CrucibleNative.unrecorded"),
    "seed of the generator": state_refusal("return self.lin(x) * torch.initial_seed()", "torch.Generator.initial_seed"),
    "deque of a config": state_refusal(
        "return self.lin(x) * self.config.sizes[0]", "Net.config.sizes, a value of the type deque",
        "class Config:\n    def __init__(self):\n        self.sizes = collections.deque([2.0])\n\nmodel = Net(Config())"),
    "write into a slot": state_refusal(
        "self.config.scale = self.config.scale + 1.0\nreturn self.lin(x) * self.config.scale",
        "the forward writes Net.config.scale, a slot",
        "@dataclasses.dataclass(slots=True)\nclass Config:\n    scale: float = 2.0\n\nmodel = Net(Config())"),
    "write into a list": state_refusal(
        "SIZES[0] = 2.0 + 0.0 * SIZES[0]\nreturn self.lin(x) * SIZES[0]", "writes the global SIZES, a list",
        "SIZES = [2.0]\nmodel = Net()"),
    "global deque": state_refusal("return self.lin(x) * SIZES[0]", "the global SIZES, a value of the type deque",
                                 "SIZES = collections.deque([2.0])\nmodel = Net()"),
    "module outside of the tree": state_refusal(
        "return self.config['drop'](self.lin(x))", "a module outside of the tree",
        "model = Net({'drop': nn.Dropout(0.5).eval()})"),
    "code that the walk misses": state_refusal(
        "made = {}\nexec(self.config, made)\nreturn made['activate'](self.lin(x))",
        "which the walk of its Python state did not reach",
        "model = Net('def activate(y):\\n    return y.relu()')"),
    "module by a computed name": state_refusal(
        "return self.lin(x) * importlib.import_module(self.config).scale",
        "importlib.import_module, which imports a module by a name that the code does not hold", MODULE_SETUP),
    "module by a computed import": state_refusal(
        "return self.lin(x) * __import__(self.config).scale",
        "builtins.__import__, which imports a module by a name that the code does not hold", MODULE_SETUP),
    "module of sys.modules": state_refusal(
        "return self.lin(x) * sys.modules['settings'].scale", "the forward reads sys.modules", MODULE_SETUP),
    "module of the imported table": state_refusal(
        "return self.lin(x) * table['settings'].scale", "the global table, which is sys.modules",
        "from sys import modules as table\n" + MODULE_SETUP),
    "list of a library module": state_refusal(
        "return self.lin(x) * len(warnings.filters)", "the forward reads warnings.filters",
        "import warnings\nmodel = Net()"),
    "recursion limit": state_refusal(
        "return self.lin(x) * sys.getrecursionlimit()", "sys.getrecursionlimit, which can read a state of the process"),
    "context of decimal": state_refusal(
        "return self.lin(x) * decimal.getcontext().prec", "getcontext, which can read a state of the process",
        "import decimal\nmodel = Net()"),
    "context variable": state_refusal(
        "return self.lin(x) * SCALE.get()", "ContextVar.get, which can read a state of the process",
        "import contextvars\nSCALE = contextvars.ContextVar('scale', default=2.0)\nmodel = Net()"),
    "setting of numpy": state_refusal(
        "return self.lin(x) * numpy.get_printoptions()['precision']",
        "numpy.get_printoptions, which reads or changes a setting of numpy"),
    "function of a C extension": state_refusal(
        "return self.lin(x) * len(extension.counts())",
        "_crucible_replay.counts, which is code of a C extension that no watch of a replay sees",
        "from crucible_native import _DispatchLib\nextension = _DispatchLib().replay_module()\nmodel = Net()"),
    # A function of Cython has a type of its own and names its module.
    "callable of a C extension": state_refusal(
        "return self.lin(x) * count()",
        "_crucible_replay.Function, which is code of a C extension that no watch of a replay sees",
        "from crucible_native import _DispatchLib\nextension = _DispatchLib().replay_module()\n"
        "class Function:\n    __module__ = extension.__name__\n    def __call__(self):\n        return 2.0\n\n"
        "count = Function()\nmodel = Net()"),
    # The module takes no function of Python as a probe, so the pins refuse the forward before the prepare.
    "class of abc with a cache token of Python": state_refusal(
        "return self.lin(x) * (2.0 if isinstance(self.config, Rated) else 3.0)",
        "abc.get_cache_token is no builtin function",
        "import abc\nclass Rated(abc.ABC):\n    pass\n\nget_token = abc.get_cache_token\n"
        "abc.get_cache_token = lambda: get_token()\nmodel = Net()"),
    "mapping of the program": state_replay(
        "return self.lin(x) * self.config.get('scale', 3.0)",
        "import collections.abc\nclass Table(collections.abc.Mapping):\n    def __getitem__(self, key):\n"
        "        return 2.0\n    def __iter__(self):\n        return iter(('scale',))\n    def __len__(self):\n"
        "        return 1\n\nmodel = Net(Table())"),
    # PyTorch copies an array with an op, whose input is a tensor on the memory of the array.
    "tensor from an array": state_refusal(
        "return self.lin(x) * torch.tensor(numpy.array([2.0], dtype=numpy.float32))",
        "data that is an array or holds a tensor", "import numpy\nmodel = Net()"),
    "flag with an argument": state_refusal(
        "return self.lin(x) * (3.0 if torch.get_autocast_dtype('cpu') == torch.float16 else 2.0)",
        "torch.get_autocast_dtype"),
    "gradient of a parameter": state_refusal(
        "return self.lin(x) * (1.0 if self.lin.weight.grad is None else 2.0)", "the gradient of a tensor with .grad"),
    "gradient under getattr": state_refusal(
        "return self.lin(x) * (1.0 if getattr(self.lin.weight, 'grad') is None else 2.0)",
        "the gradient of a tensor with .grad"),
    "functions with no state": state_replay(
        "scale = functools.reduce(operator.mul, itertools.chain([math.sqrt(4.0)], [float(numpy.sqrt(4.0))]))\n"
        "names = collections.OrderedDict(a=copy.copy(scale), b=len(list(self.modules())))\n"
        "return self.lin(x) * names['a'] + names['b'] * torch.finfo(x.dtype).eps * torch.is_tensor(x)",
        "import collections, copy, functools, itertools, math, numpy, operator\nmodel = Net()"),
    "count of the threads": torch_change("return self.lin(x).relu().sum()", "torch.set_num_threads(3)", 8, "65536, 16"),
    "kernel of an attention": torch_change(
        ATTENTION, "guard = nn.attention.sdpa_kernel(nn.attention.SDPBackend.MATH); guard.__enter__()", 8, "64, 16"),
    "flush of denormals": torch_change("return x * 1e-39 * 1e30", FLUSH, None),
    "flush of a number of Python": torch_change("return x.double() * (TINY[0] * 0.25 * 1e10)", FLUSH, None,
                                                before="TINY = [3e-308]"),
    # Under the flush, a compare of floats takes a subnormal number as zero, so the result holds the bits as integers.
    "flush of a number that no kernel computes with": torch_change(
        "return torch.cat([x.double(), torch.full((8, 1), TINY[0] * 0.25, dtype=torch.float64)], 1).view(torch.int64)",
        FLUSH, None, before="TINY = [3e-308]"),
    "flush that Python branches on": torch_change("return x * (2.0 if TINY[0] * 0.25 > 0.0 else 3.0)", FLUSH, None,
                                                  before="TINY = [3e-308]"),
    "rounding of a number of Python": torch_change("return x.double() * (ONE[0] / 3.0)", ROUND_UP, None,
                                                   before="ONE = [1.0]"),
    "flush of another thread": torch_change(
        "return x.double() * (TINY[0] * 0.25 * 1e10)",
        f"worker = threading.Thread(target=lambda: {FLUSH}); worker.start(); worker.join()", 8,
        before="import threading\nTINY = [3e-308]", moves=False),
    "replaced function of torch": torch_change(
        "return nn.functional.relu(self.lin(x)).sigmoid()", "nn.functional.relu = lambda y, inplace=False: y * 3.0", 0),
    "replaced method of a tensor": torch_change(
        "return self.lin(x).relu().sigmoid()", "torch.Tensor.relu = lambda self: self * 3.0", 0),
    "kernel above the key of the CPU": torch_change(
        "return self.lin(x).relu().sigmoid()",
        "library = torch.library.Library('aten', 'IMPL'); library.impl('relu', lambda y: y * 3.0, 'AutogradCPU')", 0),
    "kernel at the key of the CPU": torch_change(
        "return self.lin(x).relu().sigmoid()",
        "library = torch.library.Library('aten', 'IMPL'); library.impl('relu', lambda y: y * 3.0, 'CPU', allow_override=True)", 0),
    "kernel at the alias of the keys of autograd": torch_change(
        "return self.lin(x).relu().sigmoid()",
        "library = torch.library.Library('aten', 'IMPL'); library.impl('relu', lambda y: y * 3.0, 'Autograd')", 0),
    "kernel at the key BackendSelect": torch_change(
        "return self.lin(x).relu().sigmoid()",
        "library = torch.library.Library('aten', 'IMPL'); library.impl('relu', lambda y: y * 3.0, 'BackendSelect')", 0),
    "kernel at the key ADInplaceOrView": torch_change(
        "return self.lin(x).relu().sigmoid()",
        "library = torch.library.Library('aten', 'IMPL'); library.impl('relu', lambda y: y * 3.0, 'ADInplaceOrView')", 0),
    "composite kernel in the place of another one": torch_change(
        "return torch.selu(self.lin(x)).sigmoid()", "library = torch.library.Library('aten', 'IMPL'); "
        "library.impl('selu', lambda y: y * 3.0, 'CompositeImplicitAutograd', allow_override=True)", 0),
    "op whose definition goes": (ENDED_OP, ("the session replays: True", "the call raises an error: True", "no replay ran: True",
                                            "eager raises an error: True")),
    # Eager finds the composite kernel of PyTorch at the key of autograd.  Only the key of the CPU finds the new one.
    "kernel that only the key of the CPU finds": torch_change(
        "return torch.selu(self.lin(x)).sigmoid()", "library = torch.library.Library('aten', 'IMPL'); "
        "library.impl('selu', lambda y: y * 3.0, 'CompositeExplicitAutograd')", 0, moves=False),
    # The kernel of C++ gives its argument, and torch.library holds no name of it.
    "kernel of C++ above the key of the CPU": torch_change(
        "return self.lin(x).relu().sigmoid()",
        "library = torch._C._dispatch_library('IMPL', 'aten', 'AutogradCPU', 'the test', 0); "
        "library.impl_t_t('relu', 'AutogradCPU')", 0),
    # The plan holds selu.  The elu that selu runs goes through the dispatcher in a replay too, so its kernel ends no plan.
    "kernel of C++ for an op that runs another op": torch_change(
        "return torch.selu(self.lin(x)).sigmoid()",
        "library = torch._C._dispatch_library('IMPL', 'aten', 'AutogradCPU', 'the test', 0); "
        "library.impl_t_t('selu', 'AutogradCPU')", 0),
    "kernel of an op that an op of the plan runs": torch_change(
        "return torch.selu(self.lin(x)).sigmoid()",
        "library = torch.library.Library('aten', 'IMPL'); library.impl('elu', lambda y, *_: y * 3.0, 'AutogradCPU')", 8),
    # One kernel goes and another one comes between two calls, so no count of the kernels shows the change.
    "kernel of C++ in the place of another one": torch_change(
        "return self.lin(x).relu().sigmoid()", "library.reset(); library = make('relu')", 0, before=KERNEL_THAT_GOES),
    "kernel of Python in the place of another one": torch_change(
        "return self.lin(x).relu().sigmoid()", "del library; library = make('relu', lambda y: y * 3.0)", 0,
        before=PYTHON_KERNEL_THAT_GOES),
    "buffer as an argument": known_tensor_case("self.table", "model.table"),
    "global as an argument": known_tensor_case("EMPTY", "EMPTY"),
    "attribute as an argument": known_tensor_case("self.empty", "model.empty"),
    "code under a computed name": state_replay(
        "return getattr(self.config, 'ACTIVATE'.lower())(self.lin(x))",
        "def make():\n    return lambda y: y.relu()\n\nmodel = Net(types.SimpleNamespace(activate=make()))"),
    "computed name of a deque": state_refusal(
        "return self.lin(x) * getattr(KNOBS, NAME)[0]", "the global KNOBS.SIZES, a value of the type deque",
        "import types\nNAME = 'SIZES'\nKNOBS = types.SimpleNamespace(SIZES=collections.deque([2.0]))\nmodel = Net()"),
    "computed key of vars": state_refusal(
        "return self.lin(x) * vars(KNOBS)[NAME][0]", "the global KNOBS.SIZES, a value of the type deque",
        "import types\nNAME = 'SIZES'\nKNOBS = types.SimpleNamespace(SIZES=collections.deque([2.0]))\nmodel = Net()"),
    "computed key of a namespace": state_refusal(
        "return self.lin(x) * self.config.__dict__[NAME][0]", "Net.config.SIZES, a value of the type deque",
        "import types\nNAME = 'SIZES'\nmodel = Net(types.SimpleNamespace(SIZES=collections.deque([2.0])))"),
    "computed key of globals": state_refusal(
        "return self.lin(x) * globals()[NAME][0]", "the global SIZES, a value of the type deque",
        "NAME = 'SIZES'\nSIZES = collections.deque([2.0])\nmodel = Net()"),
    "constant key of vars": state_replay(
        "return self.lin(x) * vars(self.config)['scale']",
        "model = Net(types.SimpleNamespace(scale=2.0, sizes=[1, 2]))"),
    "layer list": computed_case("for name in self.layer_names:\n    x = getattr(self, name)(x)\nreturn x",
                                "model.norm0.scale = 3.0"),
    "computed submodule": computed_case("return getattr(self, f'norm{x.dim() - 2}')(x)", "model.norm0.scale = 3.0"),
    "computed buffer": computed_case("return x * getattr(self, f'{self.kind}_scale')",
                                     "model.low_scale = torch.tensor(3.0)"),
    "computed number": computed_case("return x * getattr(self, f'{self.kind}_scaling')", "model.low_scaling = 3.0"),
    "submodule by a path": computed_case("return self.get_submodule('inner.0')(x)", "model.inner[0].scale = 3.0"),
    "recorder in sessions": (RECORDER_SESSIONS, (
        "a constant name replays too: True", "a computed name replays: True",
        "the originals are back after a forward: True", "the originals are back after an exception: True",
        "the refusal names the deque: True", "the originals are back after a refusal: True",
        "a taken place gives no plan: True", "the originals are back after both threads: True",
        "the free place gives a plan: True", "the function of another tool stays, with no plan: True")),
    "recorder functions": (RECORDER_FUNCTIONS, (
        "each result and each error is the one of the original: True",
        "the names of each object that the thread asks stay: True",
        "a function over the recorder stays and calls the original: True", "the recorder holds no object: True")),
    "unread list": state_replay("return self.lin(x) * self.config.scale",
                                "model = Net(types.SimpleNamespace(scale=2.0, sizes=[1, 2]))"),
    "list of the script": state_replay("return self.lin(x) * self.config.sizes[0]",
                                       "sizes = [1, 2]\nmodel = Net(types.SimpleNamespace(sizes=(2.0, 3.0)))"),
    "memo of a function": state_replay(
        "return self.lin(x) * scale_of(2)",
        "@functools.lru_cache\ndef scale_of(power):\n    return 2.0 ** power\n\nmodel = Net()"),
    "named tuple": state_replay(
        "pair = Pair(self.lin(x), 3.0)\nreturn pair.value * pair.factor",
        "import typing\n\nclass Pair(typing.NamedTuple):\n    value: object\n    factor: float\n\nmodel = Net()"),
    "enumeration": state_replay(
        "return self.lin(x) * 2.0 if self.config.mode is Mode.DOUBLE else self.lin(x)",
        "import enum\n\nclass Mode(enum.Enum):\n    DOUBLE = 1\n\n"
        "model = Net(types.SimpleNamespace(mode=Mode.DOUBLE))"),
    "script function": state_replay(
        "return double(self.lin(x))",
        "double = torch.jit.CompilationUnit('def double(x):\\n    return x * 2.0\\n').double\nmodel = Net()"),
    "super": state_replay(
        "return super().forward(x) * self.scale",
        "class Base(Linear):\n    def forward(self, x):\n        return self.lin(x)\n\n"
        "class Net(Base):\n    forward = Net.forward\n    scale = 2.0\n\n"
        "Net.forward = types.FunctionType(Net.forward.__code__, globals(), 'forward', None,\n"
        "                                 (types.CellType(Net),))\nmodel = Net()"),
    "lazy global": state_replay(
        "global SCALE\nif SCALE is None:\n    SCALE = 2.0\nreturn self.lin(x) * SCALE", "SCALE = None\nmodel = Net()"),
    "write of a global": state_refusal("global STEP\nSTEP += 1\nreturn self.lin(x)", "writes the global STEP",
                                       "STEP = 1000\nmodel = Net()"),
    "write of a class": state_refusal("Net.calls += 1\nreturn self.lin(x) * Net.calls", "writes Net.calls",
                                      "Net.calls = 1000\nmodel = Net()"),
    "write of a module": state_refusal(
        "config.calls += 1\nreturn self.lin(x) * config.calls", "writes the global calls",
        "import types\nconfig = types.ModuleType('config')\nconfig.calls = 1000\nmodel = Net()"),
    "write of a closure variable": state_refusal(
        "return self.lin(x)", "writes the closure variable count",
        "def make():\n    count = 0\n    class Counting(Net):\n        def forward(self, x):\n"
        "            nonlocal count\n            count += 1\n            return self.lin(x) * count\n"
        "    return Counting()\n\nmodel = make()"),
    "write of a set": state_refusal(
        "NAMES.add(len(NAMES))\nreturn self.lin(x) * len(NAMES)", "the forward writes the global NAMES, a set",
        "NAMES = {'one'}\nmodel = Net()"),
    "write of a counter": state_refusal("COUNTS['calls'] += 1\nreturn self.lin(x) * 2.0", "wrote the global COUNTS",
                                        "COUNTS = {'calls': 0}\nmodel = Net()"),
    "gap": (gap_source("self.lin(x).relu() if decimal.DefaultContext.prec > 20 else self.lin(x).sigmoid()",
                       "model.lin(inputs).sigmoid()"), GAP_LINES),
    "gap in the gradient": (gap_source("self.lin(x).relu().requires_grad_(decimal.DefaultContext.prec <= 20)",
                                       "model.lin(inputs).relu().requires_grad_()"), GAP_LINES),
    "eager after": (EAGER_AFTER, ("few follows diverge: True", "no call gets a replay: True",
                                  "the reason counts the follows: True")),
    "line of an operator": refused_line("y = y * 2.0\nif y.sum() > 0:\n    y = y + 1.0", 3),
    "line after a call of the program": refused_line("y = double(y) + double(y).mean().item()", 2),
    "line of a submodule": refused_line("y = self.inner(y)", 2, "Inner.forward"),
    "line of a callback of torch": refused_line("y = torch.utils._pytree.tree_map(branch, [y])[0]", 2, "branch"),
    "line of a read with no op": refused_line("z = y * 2.0\ny = z + y.tolist()[0][0]", 3),
    "line of a deque": refused_line("z = y * 2.0\ny = z * self.sizes[0]", 3),
    "line of a write": refused_line("z = y * 2.0\nself.calls += 1\ny = z", 3),
    "number": (NUMBER, ("the session replays: True", "the outcome is DONE: True",
                        "the replay gives the bits of eager: True")),
    "module attribute": (MODULE_ATTRIBUTE, STATE_CHANGE_LINES),
    "helper": (HELPER, STATE_CHANGE_LINES),
    "defaults": (DEFAULTS, STATE_CHANGE_LINES),
    "class twice": (CLASS_TWICE, STATE_CHANGE_LINES),
    "type dict": (TYPE_DICT, STATE_CHANGE_LINES),
    "stale follow": (STALE_FOLLOW, ("the follow counts the STALE replay: True",
                                    "the follows go on with a new plan: True")),
    "proof of a plan": (PROOF, ("the bytes of the prepare replay: True", "the first other bytes are a follow: True",
                                "the follow agrees: True", "the proven plan replays each input: True",
                                "the replay gives the bits of eager: True")),
    "wrong plan": (WRONG_PLAN, ("the follows on the warm-up see nothing: True",
                                "the first other input gives the eager result: True",
                                "the follow finds the wrong plan: True")),
    "follow after ops of the script": (FOLLOW_AFTER_OPS, ("the Vigil keeps its region: True",
                                                          "the Vigil replays no region: True",
                                                          "the next call has the outcome PHASE: True",
                                                          "the two other calls are follows: True",
                                                          "the plan stays: True",
                                                          "no follow diverged: True")),
    "batch norm eval": (BATCH_NORM_EVAL, ("the session replays: True", "the outcome is DONE: True",
                                          "the replay gives the bits of eager: True")),
    "batch norm": (BATCH_NORM, ("the prepare refuses: True", "no replay ran: True")),
    "list write": (REFUSAL.format(body="        torch._foreach_add_([self.lin.bias], 0.0)\n        return self.lin(x)",
                                  outcome="MUTATES_INPUT", op="aten::_foreach_add_"),
                   ("the prepare refuses: True", "no replay ran: True")),
    "arguments": (ARGUMENTS, ("the session replays: True", "no call with a number replays: True",
                              "the default call replays: True", "each call gives the result of its number: True")),
    "number of a global object": number_change("holder.scale", "holder.scale = 3.0", before="holder = Holder()"),
    "number of a dataclass": number_change("self.config.scale", "model.config.scale = 3.0", "Config()"),
    "number of a dict": number_change("self.config['scale']", "model.config['scale'] = 3.0", "{'scale': 2.0}"),
    "number of an inner dict": number_change("self.config.inner['scale']", "model.config.inner['scale'] = 3.0",
                                             "Config()"),
    "replaced config": number_change("self.config.scale", "model.config = Config(3.0)", "Config()"),
    "number of a global dict": number_change("COUNTS['scale']", "COUNTS['scale'] = 3.0",
                                             before="COUNTS = {'scale': 2.0}"),
    "number of a closure object": number_case(CLOSURE_OBJECT, "holder.scale = 3.0"),
    "number of a closure variable": number_case(CLOSURE_VARIABLE, "set_scale(3.0)"),
    "replaced namespace": number_change("self.config.scale", "model.config.__dict__ = {'scale': 3.0}", "Holder()"),
    "replaced class": number_change("self.config.scale", "model.config.__class__ = High", "Low()",
                                    before=TWO_CLASSES),
    "replaced class of a module": number_case(SUBMODULE, "model.scaler.__class__ = Tripled"),
    "replaced namespace of a module": number_case(
        SUBMODULE, "model.scaler.__dict__ = {**vars(model.scaler), 'scale': 3.0}"),
    "default dtype": number_change("(2.0 if torch.get_default_dtype() is torch.float32 else 3.0)",
                                   "torch.set_default_dtype(torch.float64)", outcome="DISPATCH_STATE"),
    "Python flag of torch": number_change("(2.0 if torch.backends.mha.get_fastpath_enabled() else 3.0)",
                                          "torch.backends.mha.set_fastpath_enabled(False)"),
    "change from a thread": number_change(
        "self.config.scale", "writer = threading.Thread(target=setattr, args=(model.config, 'scale', 3.0)); "
        "writer.start(); writer.join()", "Holder()"),
    "number that a thread reads": state_refusal(
        "found = []\nreader = threading.Thread(target=lambda: found.append(STATE['scale']))\nreader.start()\n"
        "reader.join()\nreturn self.lin(x) * found[0]", "so start it outside of the forward",
        "import threading\nSTATE = {'scale': 2.0}\nmodel = Net()"),
    "thread that answers": state_refusal("asks.put(1)\nreturn self.lin(x) * answers.get()", "SimpleQueue",
                                         SERVING_THREAD),
    "write of the class of an object": state_refusal(
        "self.config.__class__ = High if type(self.config) is Low else Low\nreturn self.lin(x) * self.config.scale",
        "writes the class of Net.config", f"{TWO_CLASSES}\n\nmodel = Net(Low())"),
    "write of a namespace": state_refusal(
        "self.config.__dict__ = dict(vars(self.config))\nreturn self.lin(x) * self.config.scale",
        "writes the __dict__ of Net.config as a whole",
        "import types\nclass Holder:\n    scale = 2.0\n\nmodel = Net(Holder())"),
    "number of a parameter": number_change("self.lin.weight.scale", "model.lin.weight.scale = 3.0",
                                           after="model.lin.weight.scale = 2.0"),
    "number of a function": number_change("scaled.factor", "scaled.factor = 3.0",
                                          before="def scaled():\n    pass\n\nscaled.factor = 2.0"),
    "number of an import": number_change("settings.scale", "sys.modules['settings'].scale = 3.0",
                                         before=SETTINGS, first="import settings"),
    "number of a from import": number_change("scale", "sys.modules['settings'].scale = 3.0", before=SETTINGS,
                                              first="from settings import scale"),
    "number of a named import": number_change("importlib.import_module('settings').scale",
                                              "sys.modules['settings'].scale = 3.0",
                                              before=SETTINGS + "\nimport importlib"),
    "schedule": (SCHEDULE, ("the schedule follows 0, 1, 4 and 8: True", "ReplayFollow refuses 0: True",
                            "the session counts each follow: True")),
}


def main() -> int:
    """Run each case in a child of its own and report, in the order of the cases."""
    return judge_children("test_region_follow", ((name, code, (*markers, "the child ended"))
                                                 for name, (code, markers) in CASES.items()), sys.argv[1:])


if __name__ == "__main__":
    sys.exit(main())

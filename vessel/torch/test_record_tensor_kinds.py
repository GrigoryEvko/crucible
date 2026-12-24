#!/usr/bin/env python3
"""A session runs the ops of each tensor kind that Python can make, and ends no process.

The record path reads each tensor of an op in a noexcept path, where an error
of c10 or of Python ends the process.  DispatchKey::Crucible is the highest
functionality key, so the record kernel sees each tensor as the caller made
it.  The classifier of tensor_kind.h gives each tensor its kind from flags
only.  The record path reads only a tensor of a supported kind, and an op with
a tensor of another kind runs eagerly, with one count of the refusal under the
kind (crucible_dispatch_tensor_refusal_entry).

The zoo, one child process for each kind, so an abort ends only the child:

    supported  dense, inference, an inference tensor that got the data of a
               normal tensor, a conjugate and a negative view, a tensor of no
               element and an expanded tensor.  The record refuses none of
               their tensors, and the first three sessions replay.  The third
               tensor has the keys of a normal tensor and no version counter,
               so a read of its version raises an error of c10
    refused    nested, jagged, fake with and without a shape environment, a
               view of a symbolic fake tensor, a fake tensor of C++, one that
               another thread made, a view that a Meta kernel makes of it,
               meta, sparse COO and CSR, quantized, MKLDNN, functional, a
               subclass with __torch_dispatch__ over a real storage, a wrapper
               subclass, a wrapper subclass whose Python sizes raise, one whose
               Python sizes differ from the sizes that it stores, vmap and grad
               of torch.func, and a copy-on-write tensor.  The record counts
               each refusal under the kind, and the ops give the eager result.
               A tensor with the Python key routes its ops through Python below
               the recorder, so a replay that calls the kernels of ATen would
               skip that code, and the record refuses each such tensor
    threads    a task that TorchScript runs on another thread takes the state of
               its caller, and the record takes no op of it
    policies   a subclass with no __torch_dispatch__ and with a size, a stride
               or a device policy.  The program catches the RuntimeError that
               eager PyTorch gives it, and the session goes on

A session ends before the child frees its tensors, so the free of a tensor of
each kind runs after the end of the session.  vmap, grad and the wrapper
subclass whose sizes raise ended the process before the classifier: a read of
the data address of a functorch tensor and a read of the sizes of the
subclass raise an error of c10 or of Python.

Usage:
    python test_record_tensor_kinds.py

Exit 0 when each check passes, 1 otherwise.
"""

from __future__ import annotations

import json
import os
import subprocess
import sys
from dataclasses import dataclass
from pathlib import Path

# A caller starts this file by its path, so the vessel directory is not always
# on the import path.
VESSEL_DIRECTORY = Path(__file__).resolve().parent

# The most seconds of a child.
CHILD_SECONDS = 600

# The child: the setup and the body of run() of one kind, then one session that
# runs the body until the Vigil replays or the iterations end.  run() gives a
# plain tensor, or a tuple for a kind with no data, so the child compares each
# result with the eager result.  The child frees each result after the
# session, and then prints its facts.
CHILD = """
import gc
import json
import sys
sys.path.insert(0, sys.argv[1])
import torch
import torch.nn as nn
torch.set_num_threads(1)
torch.set_num_interop_threads(1)
torch.manual_seed(42)
from crucible_native import CrucibleNative

{setup}

def run():
{body}

def is_same(left, right):
    if isinstance(left, torch.Tensor):
        return torch.equal(left, right)
    return left == right

eager = run()
results = []
with CrucibleNative() as ctx:
    for _ in range({iterations}):
        results.append(run())
        ctx.flush()
        if ctx.is_compiled() and len(results) >= 4:
            break
    is_compiled = ctx.is_compiled()
    region_ops = ctx.active_num_ops()
refusals = {{name: count for name, count in ctx.tensor_refusals().items() if count != 0}}
is_each_result_eager = all(is_same(result, eager) for result in results)
del results
gc.collect()
print(f"compiled: {{is_compiled}}", flush=True)
print(f"region ops: {{region_ops}}", flush=True)
print(f"each result is eager: {{is_each_result_eager}}", flush=True)
print("refusals: " + json.dumps(refusals), flush=True)
print("the child ended", flush=True)
"""

# A wrapper subclass of no data, whose dispatch unwraps each argument into its
# plain tensor, runs the op on it, and wraps each tensor of the result.
WRAPPER = """
from torch.utils._pytree import tree_map

class Wrapped(torch.Tensor):
    @staticmethod
    def __new__(cls, inner):
        return torch.Tensor._make_wrapper_subclass(cls, inner.shape, dtype=inner.dtype, device=inner.device{policy})

    def __init__(self, inner):
        self.inner = inner

    @classmethod
    def __torch_dispatch__(cls, func, types, args=(), kwargs=None):
{sizes}
        unwrap = lambda value: value.inner if isinstance(value, Wrapped) else value
        wrap = lambda value: Wrapped(value) if isinstance(value, torch.Tensor) else value
        return tree_map(wrap, func(*tree_map(unwrap, args), **tree_map(unwrap, kwargs or {{}})))
"""


@dataclass(frozen=True)
class Case:
    """One kind of the zoo.

    Attributes:
        setup: The Python code that runs once before run()
        body: The body of run(), which gives a plain tensor or a tuple
        refused_kind: The name of the TensorKind that the record refuses, or None for a supported kind, whose
            session refuses no tensor
        must_replay: True when the session must replay a region of the ops
        iterations: The most iterations of the session
        has_no_region: True when the record must hold no op of the body, also none inside a kernel, so the session has no
            region
    """

    setup: str
    body: str
    refused_kind: str | None
    must_replay: bool = False
    iterations: int = 3
    has_no_region: bool = False


MLP = "model = nn.Sequential(nn.Linear(64, 64), nn.ReLU(), nn.Linear(64, 8)).eval()\ninputs = torch.randn(16, 64)"
FAKE = "from torch._subclasses.fake_tensor import FakeTensorMode"
# A fake tensor of C++ is no Python subclass.  It has the key Fake beside the key of its fake device, such as CPU.
CPP_FAKE = """from torch._subclasses.fake_tensor import CppFakeTensorMode
mode = CppFakeTensorMode()
with mode:
    fake = torch.ones(4, 4)
"""
# The same mode and tensor, made on another thread than the one of the session.
CPP_FAKE_OF_A_THREAD = """import threading
from torch._subclasses.fake_tensor import CppFakeTensorMode

def make():
    global mode, fake
    mode = CppFakeTensorMode()
    with mode:
        fake = torch.ones(4, 4)

maker = threading.Thread(target=make)
maker.start()
maker.join()
"""
# Ops that TorchScript runs in a task on another thread, which takes the thread state of the caller: the mode of a fake
# tensor, the keys of the dispatcher and the state of the recorder.  The Vigil has one producer thread, so the record
# takes no op of the task and counts no refusal.
FORKED = """
import warnings
warnings.simplefilter('ignore')
from torch.jit import _fork, _wait
from torch.jit._script import script

@script
def double(values: torch.Tensor) -> torch.Tensor:
    return (values * 2.0).relu()

@script
def double_in_a_task(values: torch.Tensor) -> torch.Tensor:
    return _wait(_fork(double, values))
"""
SYMBOLIC = FAKE + """
from torch.fx.experimental.symbolic_shapes import DimDynamic, ShapeEnv, StatelessSymbolicContext
mode = FakeTensorMode(shape_env=ShapeEnv())
dynamic = StatelessSymbolicContext(dynamic_sizes=[DimDynamic.DYNAMIC, DimDynamic.DYNAMIC])
fake = mode.from_tensor(torch.randn(4, 4), symbolic_context=dynamic)"""

# A subclass with no __torch_dispatch__ that asks Python for a part of its shape or for its device.  No Python code gives
# that part, so PyTorch raises a RuntimeError at each op that reads it, and the program can catch the error.  An op that
# reads no such part, such as detach, runs.
POLICY = """
class Plain(torch.Tensor):
    pass

values = torch.Tensor._make_subclass(Plain, torch.ones(2, 2), {policy})
"""
CATCH_THEN_DETACH = """    try:
        values * 2.0
    except RuntimeError as error:
        told = str(error).split(' at ')[0]
    else:
        raise AssertionError('PyTorch raises no error for a policy with no answer')
    values.detach()
    return told"""

CASES: dict[str, Case] = {
    "dense": Case(MLP, "    with torch.no_grad():\n        return model(inputs)", None, must_replay=True, iterations=64),
    "inference": Case(MLP, "    with torch.inference_mode():\n        return model(inputs).clone()", None,
                      must_replay=True, iterations=64),
    "moved_inference": Case(
        "with torch.inference_mode():\n    weight = torch.randn(4)\nweight.data = torch.randn(4)\nvalues = torch.randn(4)",
        "    with torch.no_grad():\n        return torch.tanh(values * weight) + weight", None, must_replay=True,
        iterations=64),
    "conjugate": Case("values = torch.randn(4, dtype=torch.cfloat)",
                      "    return (values.conj() * 2.0).resolve_conj()", None),
    "negative": Case("values = torch.randn(4)", "    return (torch._neg_view(values) * 2.0).resolve_neg()", None),
    "no_element": Case("values = torch.empty(0, 3)", "    return (values * 2.0).sum(0)", None),
    "expanded": Case("values = torch.randn(3, 1)", "    return values.expand(3, 4) * 2.0", None),
    "nested": Case("parts = [torch.randn(2, 3), torch.randn(4, 3)]",
                   "    return torch.cat((torch.nested.nested_tensor(parts) * 2.0).relu().unbind())", "Nested"),
    "jagged": Case("parts = [torch.randn(2, 3), torch.randn(4, 3)]",
                   "    nested = torch.nested.nested_tensor(parts, layout=torch.jagged)\n"
                   "    return torch.cat((nested * 2.0).relu().unbind())", "PythonSubclass"),
    "fake": Case(FAKE + "\nmode = FakeTensorMode()",
                 "    with mode:\n        return tuple(((torch.randn(4, 4) * 2.0).relu()).shape)", "PythonSubclass"),
    "cpp_fake": Case(CPP_FAKE, "    with mode:\n        return tuple((fake * 2.0).relu().shape)", "Fake"),
    # The Meta kernel of cumsum expands a view of its input.  The view has the key of the CPU and no key Fake.
    "cpp_fake_view_in_a_kernel": Case(CPP_FAKE, "    with mode:\n        return tuple(fake.cumsum(0).shape)", "Meta",
                                      iterations=16, has_no_region=True),
    "cpp_fake_of_another_thread": Case(CPP_FAKE_OF_A_THREAD,
                                       "    with mode:\n        return tuple((fake * 2.0).relu().shape)", "Fake",
                                       iterations=16, has_no_region=True),
    "cpp_fake_in_a_task": Case(CPP_FAKE + FORKED, "    with mode:\n        return tuple(double_in_a_task(fake).shape)",
                               None, iterations=16, has_no_region=True),
    "symbolic": Case(SYMBOLIC, "    with mode:\n        return str((fake * 2.0).relu().shape[0]).startswith('s')",
                     "PythonSubclass"),
    "symbolic_view": Case(SYMBOLIC, "    with mode:\n        return tuple((fake[0] * 2.0).shape)[0] == 4",
                          "PythonSubclass"),
    "meta": Case("", "    return tuple((torch.empty(4, 4, device='meta') * 2.0).shape)", "Meta"),
    "sparse": Case("values = torch.randn(3, 3)", "    return (values.to_sparse() * 2.0).to_dense()", "Sparse"),
    "csr": Case("import warnings\nwarnings.simplefilter('ignore')\nvalues = torch.randn(3, 3)",
                "    return (values.to_sparse_csr() * 2.0).to_dense()", "SparseCompressed"),
    "quantized": Case("import warnings\nwarnings.simplefilter('ignore')\nvalues = torch.randn(4)",
                      "    return torch.quantize_per_tensor(values, 0.1, 0, torch.quint8).dequantize()", "Quantized"),
    "mkldnn": Case("values = torch.randn(3, 3)", "    return (values.to_mkldnn() + values.to_mkldnn()).to_dense()",
                   "Mkldnn"),
    "functional": Case("values = torch.randn(4)",
                       "    def change(x):\n        y = x.clone()\n        y.add_(1.0)\n        return y * 2.0\n"
                       "    return torch.func.functionalize(change)(values)", "Functional"),
    "vmap": Case("values = torch.randn(3, 4)", "    return torch.func.vmap(lambda row: (row * 2.0).sum())(values)",
                 "FunctorchBatched"),
    "grad": Case("values = torch.randn(4)", "    return torch.func.grad(lambda x: (x * x).sum())(values)",
                 "FunctorchGradWrapper"),
    "dispatch_subclass": Case(
        "class Dispatched(torch.Tensor):\n"
        "    @classmethod\n"
        "    def __torch_dispatch__(cls, func, types, args=(), kwargs=None):\n"
        "        with torch._C._DisableTorchDispatch():\n"
        "            return func(*args, **(kwargs or {}))\n"
        "values = torch.Tensor._make_subclass(Dispatched, torch.ones(2, 3))\n"
        "other = torch.ones(2, 3)",
        "    return torch.ops.aten.add.Tensor(values, other)", "PythonSubclass"),
    "wrapper_subclass": Case(WRAPPER.format(policy="", sizes="        pass") + "\nvalues = torch.randn(4)",
                             "    return (Wrapped(values) * 2.0).inner", "PythonSubclass"),
    "raising_sizes": Case(
        WRAPPER.format(policy=", dispatch_sizes_strides_policy='sizes'",
                       sizes="        if func is torch.ops.aten.size.default:\n"
                             "            raise RuntimeError('this subclass gives no sizes')")
        + "\nvalues = torch.randn(4)",
        "    return (Wrapped(values) * 2.0).inner", "PythonSubclass"),
    "answering_sizes": Case(
        WRAPPER.format(policy=", dispatch_sizes_strides_policy='sizes'",
                       sizes="        if func in (torch.ops.aten.size.default, torch.ops.aten.sym_size.default):\n"
                             "            return (2, 2)\n"
                             "        if func is torch.ops.aten.dim.default:\n"
                             "            return 2")
        + "\nvalues = torch.randn(4)",
        "    wrapped = Wrapped(values)\n"
        "    return tuple(wrapped.shape), tuple(wrapped.inner.shape), (wrapped * 2.0).inner.tolist()", "PythonSubclass"),
    "sizes_policy": Case(POLICY.format(policy="dispatch_sizes_strides_policy='sizes'"), CATCH_THEN_DETACH, None),
    "strides_policy": Case(POLICY.format(policy="dispatch_sizes_strides_policy='strides'"), CATCH_THEN_DETACH, None),
    "device_policy": Case(POLICY.format(policy="dispatch_device=True"), CATCH_THEN_DETACH, None),
    "copy_on_write": Case("values = torch.randn(4)", "    return torch._lazy_clone(values) * 2.0", "CopyOnWrite"),
}


def run_child(code: str) -> subprocess.CompletedProcess[str] | None:
    """Run CODE in a child interpreter with the vessel directory, and give its result, or None after a timeout."""
    try:
        return subprocess.run([sys.executable, "-E", "-B", "-c", code, str(VESSEL_DIRECTORY)],
                              env=dict(os.environ), capture_output=True, text=True, timeout=CHILD_SECONDS,
                              check=False)
    except subprocess.TimeoutExpired:
        return None


def fact_of(stdout: str, prefix: str) -> str | None:
    """The text after PREFIX on the first line of STDOUT that starts with it, or None."""
    for line in stdout.splitlines():
        if line.startswith(prefix):
            return line[len(prefix):]
    return None


def problems_of(name: str, case: Case) -> list[str]:
    """Run the child of one kind, and give the problems of its facts."""
    child = run_child(CHILD.format(setup=case.setup, body=case.body, iterations=case.iterations))
    if child is None:
        return [f"{name}: the child did not end in {CHILD_SECONDS} s"]
    if child.returncode != 0 or "the child ended" not in child.stdout:
        return [f"{name}: the child ends with {child.returncode}: {child.stderr[-2000:]!r}"]
    problems: list[str] = []
    if fact_of(child.stdout, "each result is eager: ") != "True":
        problems.append(f"{name}: a result differs from the eager result")
    if case.must_replay and fact_of(child.stdout, "compiled: ") != "True":
        problems.append(f"{name}: the session does not replay")
    if case.has_no_region and fact_of(child.stdout, "region ops: ") != "0":
        problems.append(f"{name}: the record holds an op of the body: the region has "
                        f"{fact_of(child.stdout, 'region ops: ')} ops")
    refusals: dict[str, int] = json.loads(fact_of(child.stdout, "refusals: ") or "{}")
    if case.refused_kind is None and refusals:
        problems.append(f"{name}: the record refuses a tensor of a supported kind: {refusals}")
    if case.refused_kind is not None and refusals.get(case.refused_kind, 0) == 0:
        problems.append(f"{name}: the record counts no refusal of the kind {case.refused_kind}: {refusals}")
    return problems


def main() -> int:
    """Run each kind of the zoo and report."""
    import torch

    problems: list[str] = []
    for name, case in CASES.items():
        if name == "mkldnn" and not torch.backends.mkldnn.is_available():
            continue
        problems.extend(problems_of(name, case))
    for line in problems:
        print(f"  FAIL: {line}")
    if problems:
        return 1
    print("test_record_tensor_kinds: each check passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())

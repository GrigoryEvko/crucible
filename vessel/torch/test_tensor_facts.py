#!/usr/bin/env python3
"""Each fact of a tensor that Python reads with no op is compared by the plan or refused by the prepare.

A forward can branch on a fact of its argument, such as x.requires_grad or
x._version, and a replay runs no Python of the forward.  So a fact that differs
between two arguments must end the plan, or no plan can exist.  Each case calls
a forward 40 times with one tensor and 40 times with another one of the same
size, and it compares each result with the one of eager.

    census      the name of an operator of ATen that runs no op has its reason in
                the tables of tensor_names.py, or it is a refused one, and each
                listed name exists
    names       one question for a name gives the answer of the list of each operator that the
                dispatcher holds
    compared    no result is wrong, and the calls with the first tensor replay
    refused     no result is wrong, and the refusal holds the name
    identity    each form that asks for the identity of a tensor is refused
    long code   the names of a function with more than 128 names have the same
                class as those of a short one
    replayed    a forward that asks for a fact which its tensors do not have,
                for the identity of a parameter or for an attribute of its own
                object with the name of a fact, replays

Usage:
    python test_tensor_facts.py [CASE ...]

Exit 0 when each case passes, 1 otherwise.
"""

from __future__ import annotations

import functools
import operator
import sys
import types
import warnings
import weakref
import zlib
from collections.abc import Callable, Iterable
from pathlib import Path
from typing import Any

import torch
from torch import nn
from torch.utils._python_dispatch import TorchDispatchMode
from torch.utils.weak import WeakTensorKeyDictionary

sys.path.insert(0, str(Path(__file__).resolve().parent))

from case_runner import run_cases
from crucible_native import CrucibleNative, ReplayOutcome
from replay_pins import Read, ReadKind, reads_of
from tensor_names import (AUTOGRAD_CALLS, FACT_CALLS, KNOWN_FUNCTIONS, KNOWN_NAMES, TENSOR_FACTS, compared_names,
                          is_known_function, is_known_tensor_name, is_silent_name, refused_names, silent_names)

SIZE = 4
CALLS = 80
# The call that brings the second tensor.  A plan has its proof long before it.
CHANGE = 40

class OpCount(TorchDispatchMode):
    """A count of the ops that run in the mode."""

    def __init__(self) -> None:
        """Start at zero."""
        super().__init__()
        self.count = 0

    def __torch_dispatch__(self, func: Any, types: Any, args: Any = (), kwargs: Any = None) -> Any:
        """Count the op, and run it."""
        self.count += 1
        return func(*args, **(kwargs or {}))


def runs_no_op(call: Callable[[torch.Tensor], Any]) -> bool:
    """True for a call that gives a value of a tensor with no op.

    A call that raises an error of any class needs arguments or another kind of a tensor.
    """
    try:
        with OpCount() as ops, warnings.catch_warnings():
            warnings.simplefilter("ignore")
            call(torch.ones(SIZE))
    except Exception:
        return False
    return ops.count == 0


def read_or_call(name: str) -> Callable[[torch.Tensor], Any]:
    """The read of a field of a tensor, or the call of a method with no argument."""

    def run(tensor: torch.Tensor) -> Any:
        """Read the name, and call its value."""
        value = getattr(tensor, name)
        return value() if callable(value) else value

    return run


def judge_census() -> list[str]:
    """Judge the tables of tensor_names.py against the PyTorch of this run.

    The name of an operator of ATen is a known one.  So such a name that runs no op needs a reason in a table, or it is
    a refused one.  Linear in the names.
    """
    listed = [name for names in KNOWN_NAMES.values() for name in names.split()]
    functions = [name for names in KNOWN_FUNCTIONS.values() for name in names.split()]
    judged = refused_names() | set(listed) | set(functions)
    quiet = {name for name in dir(torch.Tensor)
             if name not in judged and is_known_tensor_name(name) and runs_no_op(read_or_call(name))}
    owner = torch._C._VariableFunctions
    quiet |= {name for name in dir(owner)
              if name not in judged and is_known_function(name) and runs_no_op(getattr(owner, name))}
    problems = [f"{name} runs no op and has no reason.  Put it into a table of tensor_names.py: a known name when the "
                f"plan compares its fact or when it is the same for each tensor, and else a refused one"
                for name in sorted(quiet)]
    problems += [f"{name} has two reasons" for name in sorted({name for name in listed if listed.count(name) > 1})]
    problems += [f"{name} is a known and a refused name" for name in sorted(refused_names() & {*listed, *functions})]
    problems += [f"torch.Tensor has no name {name}" for name in sorted(listed) if not hasattr(torch.Tensor, name)]
    problems += [f"torch has no function {name}" for name in sorted(functions)
                 if not any(hasattr(owner, name) for owner in (torch, torch._C, torch._C._nn,
                                                               torch._C._dynamo.eval_frame, type))]
    return problems


def judge_names() -> list[str]:
    """Compare the answer for one name with the list of each operator of the dispatcher, for each name of a tensor, of a
    function of torch, of the tables, of an operator and of the table of torch.jit, which holds more names.

    Linear in the names.
    """
    listed = {name for names in KNOWN_NAMES.values() for name in names.split()}
    functions = {name for names in KNOWN_FUNCTIONS.values() for name in names.split()}
    operators = {name.removeprefix("aten::").partition(".")[0]
                 for name in torch._C._dispatch_get_all_op_names() if name.startswith("aten::")}
    of_jit = {schema.name.removeprefix("aten::") for schema in torch._C._jit_get_all_schemas()
              if schema.name.startswith("aten::")}
    others = {"", "add.Tensor", "aten::add", "no name", "a_name_of_no_one", "größe", "add\u0301", "a\ud800"}
    asked = {*dir(torch.Tensor), *dir(torch._C._VariableFunctions), *dir(torch._C), *dir(torch._C._nn), *refused_names(),
             *listed, *functions, *operators, *of_jit, *others}
    known, known_calls = (operators | listed) - refused_names(), (operators | functions) - refused_names()
    problems = [] if len(operators) > 1_000 and of_jit - operators else [f"PyTorch lists {len(operators)} operators"]
    for question, answers in ((is_known_tensor_name, known), (is_known_function, known_calls),
                              (is_silent_name, known - compared_names())):
        wrong = sorted(name for name in asked if question(name) is not (name in answers))
        problems += [f"{question.__name__} gives another answer than the list for {len(wrong)} of {len(asked)} names, such as "
                     f"{wrong[:5]}"] if wrong else []
    return problems + ([] if silent_names() == known - compared_names() else ["silent_names leaves an asked name out"])


def judge_no_signature() -> list[str]:
    """Call each known function with no signature with a tensor of each kind, and look for an answer that differs."""
    forms: dict[str, Callable[[Callable[..., Any], torch.Tensor], Any]] = {
        "alone": lambda function, tensor: function(tensor),
        "in a list": lambda function, tensor: function([tensor]),
        "in a tuple": lambda function, tensor: function((tensor,)),
        "in a dict": lambda function, tensor: function({"value": tensor}),
        "as a key": lambda function, tensor: function({tensor: 1}),
        "after a text": lambda function, tensor: function("text", tensor),
        "after a number": lambda function, tensor: function(0, [tensor]),
        "after a function": lambda function, tensor: function(len, (tensor,)),
        "before a bool": lambda function, tensor: function(tensor, True),
        "in a list before a bool": lambda function, tensor: function([tensor], True),
        "by a keyword": lambda function, tensor: function(enabled=tensor),
        "by another keyword": lambda function, tensor: function(True, tensor=tensor),
    }
    functions = {"__instancecheck__": type.__instancecheck__.__get__(torch.nn.Linear),
                 "_set_grad_enabled": torch._C._set_grad_enabled,
                 "_log_api_usage_once": torch._C._log_api_usage_once,
                 "set_eval_frame": torch._C._dynamo.eval_frame.set_eval_frame}
    problems = []
    for name, function in functions.items():
        for form, call in forms.items():
            answers = set()
            for make in KINDS.values():
                tensor = make()
                try:
                    answers.add(repr(call(function, tensor)))
                except TypeError:
                    answers.add("an error")
            if answers != {"an error"} and (name != "__instancecheck__" or answers != {"False"}):
                problems.append(f"{name} with a tensor {form} gives {sorted(answers)}")
    listed = {name for names in KNOWN_FUNCTIONS.values() for name in names.split()}
    return problems + [f"{name} is no known function" for name in functions if name not in listed]


def in_mode(mode: Callable[[], Any], make: Callable[[], torch.Tensor]) -> torch.Tensor:
    """The tensor that a function makes in a mode."""
    with mode():
        return make()


def ones(**options: Any) -> torch.Tensor:
    """A tensor of ones."""
    return torch.ones(SIZE, **options)


def leaf() -> torch.Tensor:
    """Ones that require a gradient."""
    return ones(requires_grad=True)


def changed(tensor: torch.Tensor, change: Callable[[torch.Tensor], Any]) -> torch.Tensor:
    """The tensor after a change of it."""
    with torch.enable_grad():
        change(tensor)
    return tensor


def result(of: Callable[[torch.Tensor], torch.Tensor]) -> torch.Tensor:
    """The result of ops on a leaf in grad mode."""
    return in_mode(torch.enable_grad, lambda: of(leaf()))


def extreme(index: int) -> torch.Tensor:
    """One of the two results of torch.aminmax, which are equal, of rows of ones that require a gradient."""
    return in_mode(torch.enable_grad, lambda: torch.aminmax(torch.ones(SIZE, SIZE, requires_grad=True), dim=0)[index])


KEPT: list[Any] = []

# Each kind of a tensor of ones, by its name.
KINDS: dict[str, Callable[[], torch.Tensor]] = {
    "plain": ones,
    "leaf": leaf,
    "view": lambda: torch.ones(SIZE * 2)[:SIZE],
    "view of another base": lambda: torch.ones(SIZE * 3)[:SIZE],
    "view with a stride": lambda: torch.ones(SIZE * 2)[::2],
    "view with an offset": lambda: torch.ones(SIZE * 2)[SIZE:],
    "inference": lambda: in_mode(torch.inference_mode, ones),
    "negative": lambda: torch._neg_view(-ones()),
    "complex": lambda: ones(dtype=torch.complex64),
    "conjugate": lambda: ones(dtype=torch.complex64).conj(),
    "zeros with no storage": lambda: torch._efficientzerotensor((SIZE,)),
    "lazy clone": lambda: torch._lazy_clone(ones()),
    "written": lambda: changed(torch.zeros(SIZE), lambda tensor: tensor.fill_(1.0)),
    "with a gradient": lambda: changed(ones(), lambda tensor: setattr(tensor, "grad", ones())),
    "leaf with an element type": lambda: changed(leaf(), lambda tensor: setattr(tensor, "grad_dtype", None)),
    "leaf with a hook": lambda: changed(leaf(), lambda tensor: tensor.register_hook(lambda gradient: gradient)),
    "leaf with a later hook": lambda: changed(
        leaf(), lambda tensor: tensor.register_post_accumulate_grad_hook(lambda _tensor: None)),
    "product": lambda: result(lambda tensor: tensor * 1.0),
    "sum": lambda: result(lambda tensor: tensor + 0.0),
    "product of a sum": lambda: result(lambda tensor: (tensor + 0.0) * 1.0),
    "product that keeps its gradient": lambda: changed(result(lambda tensor: tensor * 1.0),
                                                       lambda tensor: tensor.retain_grad()),
    "first of two results": lambda: extreme(0),
    "second of two results": lambda: extreme(1),
    "held": lambda: changed(ones(), lambda tensor: KEPT.append(tensor.view_as(tensor))),
}

FACTS_BY_C = operator.attrgetter("_version")
MEMO = WeakTensorKeyDictionary()
# A module of the program with another file than this test.
HELPER = types.ModuleType("fact_helper")
exec(compile("def read_version(tensor):\n    return tensor._version\n", "fact_helper.py", "exec"), vars(HELPER))


@functools.lru_cache(maxsize=None)
def compute_memo(tensor: torch.Tensor) -> float:
    """A number that a memo holds for each tensor."""
    return float(tensor.dim())


# Each forward that a plan compares: the first kind, the second kind and the read.
COMPARES: dict[str, tuple[str, str, Callable[[torch.Tensor], Any]]] = {
    "requires_grad": ("plain", "leaf", lambda tensor: tensor.requires_grad),
    "_any_requires_grad": ("plain", "leaf", lambda tensor: torch._C._any_requires_grad(tensor)),
    "is_leaf": ("leaf", "product", lambda tensor: tensor.is_leaf),
    "stride": ("view", "view with a stride", lambda tensor: tensor.stride()),
    "is_contiguous": ("view", "view with a stride", lambda tensor: tensor.is_contiguous()),
    "storage_offset": ("view", "view with an offset", lambda tensor: tensor.storage_offset()),
    "is_neg": ("view", "negative", lambda tensor: tensor.is_neg()),
    "_get_tensor_metadata": ("view", "negative", lambda tensor: torch._C._get_tensor_metadata(tensor)),
    "is_conj": ("complex", "conjugate", lambda tensor: tensor.is_conj()),
    "dtype": ("plain", "complex", lambda tensor: tensor.dtype),
    "_is_zerotensor": ("plain", "zeros with no storage", lambda tensor: tensor._is_zerotensor()),
    "_is_cow_tensor": ("plain", "lazy clone", lambda tensor: torch._C._is_cow_tensor(tensor)),
}

# Each forward that the prepare refuses: the name in the refusal, the two kinds and the read.
REFUSES: dict[str, tuple[str, str, str, Callable[[torch.Tensor], Any]]] = {
    "grad": ("grad", "plain", "with a gradient", lambda tensor: tensor.grad is None),
    "_grad": ("_grad", "plain", "with a gradient", lambda tensor: tensor._grad is None),
    "grad_dtype": ("grad_dtype", "leaf", "leaf with an element type", lambda tensor: tensor.grad_dtype),
    "_has_grad_dtype_override": ("_has_grad_dtype_override", "leaf", "leaf with an element type",
                                 lambda tensor: tensor._has_grad_dtype_override),
    "retains_grad": ("retains_grad", "product", "product that keeps its gradient", lambda tensor: tensor.retains_grad),
    "_backward_hooks": ("_backward_hooks", "leaf", "leaf with a hook", lambda tensor: tensor._backward_hooks is None),
    "_post_accumulate_grad_hooks": ("_post_accumulate_grad_hooks", "leaf", "leaf with a later hook",
                                    lambda tensor: tensor._post_accumulate_grad_hooks is None),
    "_version": ("_version", "plain", "written", lambda tensor: tensor._version),
    "_version by a text": ("_version", "plain", "written", lambda tensor: getattr(tensor, "_version")),
    "_version by a computed name": ("_version", "plain", "written",
                                    lambda tensor: getattr(tensor, "_ver" + str("sion"))),
    "_version by C code": ("_version", "plain", "written", lambda tensor: FACTS_BY_C(tensor)),
    "_version in another module": ("_version", "plain", "written", lambda tensor: HELPER.read_version(tensor)),
    "_cdata": ("_cdata", "plain", "plain", lambda tensor: tensor._cdata),
    "_use_count": ("_use_count", "plain", "held", lambda tensor: tensor._use_count()),
    "is_pinned": ("is_pinned", "plain", "plain", lambda tensor: tensor.is_pinned()),
    "grad_fn, its name": ("grad_fn", "product", "sum", lambda tensor: tensor.grad_fn.name()),
    "grad_fn, its class": ("grad_fn", "product", "sum", lambda tensor: type(tensor.grad_fn).__name__),
    "grad_fn, the next one": ("grad_fn", "product", "product of a sum",
                              lambda tensor: tensor.grad_fn.next_functions[0][0].name()),
    "_grad_fn": ("_grad_fn", "product", "sum", lambda tensor: tensor._grad_fn.name()),
    "output_nr": ("output_nr", "first of two results", "second of two results", lambda tensor: tensor.output_nr),
    "_base": ("_base", "view", "view of another base", lambda tensor: tensor._base.shape),
    "_base is None": ("_base", "plain", "view", lambda tensor: tensor._base is None),
    "_view_func": ("_view_func", "plain", "view", lambda tensor: tensor._view_func(torch.ones(SIZE)) is None),
    "_view_func_unsafe": ("_view_func_unsafe", "plain", "view",
                          lambda tensor: tensor._view_func_unsafe(torch.ones(SIZE)) is None),
    "_rev_view_func_unsafe": ("_rev_view_func_unsafe", "view", "view of another base",
                              lambda tensor: tensor._rev_view_func_unsafe is None),
    "__weakref__": ("__weakref__", "plain", "view", lambda tensor: tensor.__weakref__ is None),
    "_is_view": ("_is_view", "plain", "view", lambda tensor: tensor._is_view()),
    "_is_view by C code": ("_is_view", "plain", "view",
                           lambda tensor: next(iter(map(torch.Tensor._is_view, [tensor])))),
    "is_inference": ("is_inference", "plain", "inference", lambda tensor: tensor.is_inference()),
    "torch.is_inference": ("is_inference", "plain", "inference", lambda tensor: torch.is_inference(tensor)),
    "_dispatch_keys": ("_dispatch_keys", "plain", "inference", lambda tensor: torch._C._dispatch_keys(tensor)),
    "_dispatch_key_set": ("_dispatch_key_set", "plain", "inference",
                          lambda tensor: torch._C._dispatch_key_set(tensor)),
    "_is_view by the class": ("_is_view", "plain", "view", lambda tensor: torch.Tensor._is_view(tensor)),
    "_version by code of torch": ("grad_fn", "product", "sum",
                                  lambda tensor: torch.autograd.graph.get_gradient_edge(tensor).node.name()),
    "is_inference by a bound method": ("is_inference", "plain", "inference",
                                       lambda tensor: operator.call(tensor.is_inference)),
    "register_hook": ("register_hook", "leaf", "leaf", lambda tensor: tensor.register_hook(lambda _grad: None) and 1),
    "register_post_accumulate_grad_hook": (
        "register_post_accumulate_grad_hook", "leaf", "leaf",
        lambda tensor: tensor.register_post_accumulate_grad_hook(lambda _leaf: None) and 1),
    "retain_grad": ("retain_grad", "product", "product", lambda tensor: tensor.retain_grad()),
    "backward": ("backward", "plain", "plain", lambda tensor: callable(tensor.backward)),
    "reinforce": ("reinforce", "plain", "plain", lambda tensor: callable(tensor.reinforce)),
}

# Each form that asks for the identity of a tensor, with the function that the refusal names.
IDENTITIES: dict[str, tuple[str, Callable[[torch.Tensor], Any]]] = {
    "id": ("id", lambda tensor: id(tensor)),
    "hash": ("hash", lambda tensor: hash(tensor)),
    "set": ("hash", lambda tensor: len({tensor})),
    "dict": ("hash", lambda tensor: {tensor: 1}.get(tensor)),
    "weak reference as a key": ("hash", lambda tensor: len({weakref.ref(tensor)})),
    "lru_cache": ("hash", lambda tensor: compute_memo(tensor)),
    "WeakTensorKeyDictionary": ("id", lambda tensor: MEMO.get(tensor, 0)),
    "__hash__ of object": ("__hash__", lambda tensor: object.__hash__(tensor)),
    "__repr__ of object": ("__repr__", lambda tensor: object.__repr__(tensor)),
}

# Each forward that must replay for the kind.
REPLAYS: dict[str, tuple[str, Callable[[torch.Tensor], Any]]] = {
    "grad_fn of a leaf": ("leaf", lambda tensor: tensor.grad_fn is None),
    "output_nr of a leaf": ("leaf", lambda tensor: tensor.output_nr),
    "is of two tensors": ("plain", lambda tensor: tensor is not None),
}


class Asking(nn.Module):
    """One more than the source, times a number that a read of the tensor gives."""

    def __init__(self, read: Callable[[torch.Tensor], Any]) -> None:
        """Keep the function, and make a parameter."""
        super().__init__()
        self.read = read
        self.weight = nn.Parameter(torch.ones(SIZE))

    def forward(self, tensor: torch.Tensor, source: torch.Tensor) -> torch.Tensor:
        """Run the ops with the number of the read."""
        return source * number_of(self.read(tensor)) + tensor


class AskingParameters(Asking):
    """The same with the identities of the parameters of the module."""

    def forward(self, tensor: torch.Tensor, source: torch.Tensor) -> torch.Tensor:
        """Run the ops with the count of the parameters."""
        return source * len({id(one) for one in self.parameters()}) * len(set(self.parameters())) + tensor


class AskingItself(Asking):
    """The same with attributes of the module and of its configuration that have names of facts and of host reads."""

    def __init__(self) -> None:
        """Set the attributes."""
        super().__init__(lambda _tensor: None)
        self._base = 2.0
        self.storage = 3.0
        self.config = types.SimpleNamespace(is_inference=True)

    def forward(self, tensor: torch.Tensor, source: torch.Tensor) -> torch.Tensor:
        """Run the ops with the attributes."""
        return source * max(self._base, self.storage) * self.config.is_inference + tensor


def number_of(value: Any) -> float:
    """A small number that tells two values apart."""
    return float(zlib.crc32(repr(value).encode()) % 997 + 1)


def judge(model: Asking, first: str, second: str, refusal: str | None, name: str) -> Iterable[str]:
    """Call a module with a tensor of each kind, and compare each result with the one of its own forward.

    refusal is the text that the refusal must hold, or None for a forward
    whose calls with the first tensor must replay.  The second tensor can be of
    a kind that no plan takes.
    """
    torch.manual_seed(1)
    wrong = 0
    tensor = KINDS[first]()
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        for call in range(CALLS):
            if call == CHANGE:
                tensor = KINDS[second]()
                replays, early = ctx.replay_outcomes[ReplayOutcome.DONE], ctx.replay_refusal
            source = torch.rand(SIZE)
            given = model(tensor, source)
            with ctx.unrecorded():
                wrong += int(not torch.equal(given, type(model).forward(model, tensor, source)))
            ctx.flush()
        done, text = ctx.replay_outcomes[ReplayOutcome.DONE], str(ctx.replay_refusal)
    if wrong != 0:
        yield f"{name}: {wrong} of {CALLS} calls give a wrong result"
    if refusal is None and (replays == 0 or early is not None):
        yield f"{name}: {replays} calls replay before the change, and the refusal is {early!r}"
    if refusal is not None and (done != 0 or refusal not in text):
        yield f"{name}: {done} calls replay, and the refusal is {text!r}"


def judge_compared() -> list[str]:
    """Judge each forward of COMPARES."""
    return [problem for name, (first, second, read) in COMPARES.items()
            for problem in judge(Asking(read), first, second, None, name)]


def judge_refused() -> list[str]:
    """Judge each forward of REFUSES, and find a refused name with no forward."""
    names = TENSOR_FACTS.keys() | FACT_CALLS | AUTOGRAD_CALLS
    problems = [f"{name} has no forward" for name in sorted(names - {row[0] for row in REFUSES.values()})]
    return problems + [problem for name, (fact, first, second, read) in REFUSES.items()
                       for problem in judge(Asking(read), first, second, fact, name)]


def judge_identity() -> list[str]:
    """Judge each forward of IDENTITIES."""
    return [problem for name, (function, read) in IDENTITIES.items()
            for problem in judge(Asking(read), "plain", "plain", f"the identity of a tensor with {function},", name)]


def judge_long_code() -> list[str]:
    """Judge the reads of a method of 200 names, whose later loads take a prefix of the bytecode."""
    lines = ["class Long:", "    def forward(self, rows):", *(f"        rows.name{index}" for index in range(200)),
             "        self._base", "        rows[0]._version", "        return map(torch.Tensor._is_view, rows)"]
    namespace: dict[str, Any] = {}
    exec(compile("\n".join(lines), "long_code.py", "exec"), namespace)
    found = {read for read in reads_of(namespace["Long"].forward.__code__)
             if read.kind in (ReadKind.VALUE, ReadKind.FACT)}
    wanted = {Read(ReadKind.VALUE, "_is_view"), Read(ReadKind.FACT, "_version")}
    return [] if found == wanted else [f"the reads are {sorted(read.name for read in found)}, not those of {wanted}"]


def judge_replayed() -> list[str]:
    """Judge each forward of REPLAYS, and the ones that ask for their parameters and for their own attributes."""
    problems = [problem for name, (kind, read) in REPLAYS.items()
                for problem in judge(Asking(read), kind, kind, None, name)]
    problems += judge(AskingParameters(lambda _tensor: None), "plain", "plain", None, "parameters")
    problems += judge(AskingItself(), "plain", "view", None, "own attributes")
    return problems


CASES: dict[str, Callable[[], list[str]]] = {
    "census": judge_census,
    "names": judge_names,
    "no signature": judge_no_signature,
    "compared": judge_compared,
    "refused": judge_refused,
    "identity": judge_identity,
    "long code": judge_long_code,
    "replayed": judge_replayed,
}


def main(names: list[str]) -> int:
    """Run the named cases, or each case (run_cases)."""
    torch.set_num_threads(1)
    return run_cases("test_tensor_facts", CASES, names)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

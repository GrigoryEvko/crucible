#!/usr/bin/env python3
"""Each fact of a tensor that Python reads with no op is compared by the plan or refused by the prepare.

A forward can branch on a fact of its argument, such as x.requires_grad or
x._version, and a replay runs no Python of the forward.  So a fact that differs
between two arguments must end the plan, or no plan can exist.  Each case calls
a forward 40 times with one tensor and 40 times with another one of the same
size, and it compares each result with the one of eager.

    census      each name of torch.Tensor and of torch._C that gives a fact has
                a word in this file: compared by the plan, refused, or the same
                for each tensor.  A name that a new PyTorch adds has none, and
                the case fails with the name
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
from replay_pins import FACT_CALLS, TENSOR_FACTS, Read, ReadKind, reads_of
from test_host_reads import FACTS_OF_A_TENSOR, FUNCTION_NAMES, TENSOR_NAMES

SIZE = 4
CALLS = 80
# The call that brings the second tensor.  A plan has its proof long before it.
CHANGE = 40

# The names that the place of a tensor holds (TensorPlace of crucible_fallback.cpp), by the part of the place.
COMPARED = {
    "the device": "__dlpack_device__ _torchDeviceToDLDevice device get_device is_cpu is_cuda is_ipu is_maia is_meta "
                  "is_mps is_mtia is_vulkan is_xla is_xpu",
    "the element type": "dtype element_size is_complex is_floating_point is_signed itemsize",
    "the sizes, the strides and the offset":
        "__len__ _non_sym_sizes dim dim_order is_contiguous nbytes ndim ndimension nelement numel shape size "
        "storage_offset stride",
    "the negative and the conjugate bit": "_get_tensor_metadata is_conj is_neg",
    "the gradient state": "_any_requires_grad is_leaf requires_grad",
    # Each other kind has no place (TensorKind of tensor_kind.h).
    "the kind of the tensor":
        "_dispatch_isTensorSubclassLike _has_storage _has_storage_data _has_symbolic_sizes_strides _is_cow_tensor "
        "_is_zerotensor _python_dispatch is_mkldnn is_nested is_quantized is_sparse is_sparse_csr layout",
    "facts of this table, from which the function computes its result":
        "_DTensor_compute_global_tensor_info _check_sparse_tensor_invariants _conv_determine_backend_memory_format "
        "_get_cudnn_batch_norm_reserve_space_size _group_tensors_by_device_and_dtype _infer_size "
        "_select_batch_norm_backend _select_conv_backend",
}

# The names that give no fact in which two tensors of one place can differ, by the reason.
SAME = {
    "Python cannot set the name of a tensor": "name",
    "a constant of the class": "is_distributed volatile",
    "the tensor itself for a tensor that is so already, and an op for each other one":
        "conj conj_physical contiguous flatten positive real resolve_conj resolve_neg to to_dense",
    "a write of the gradient state, which no plan holds": "detach_ requires_grad_",
    "Python finds no operand of integers":
        "__and__ __iand__ __ilshift__ __ior__ __irshift__ __ixor__ __lshift__ __or__ __rshift__ __xor__",
}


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


def runs_no_op(name: str) -> bool:
    """True for a name of a tensor that gives a value with no op, as a field or as a call with no argument.

    A name that raises an error of any class needs arguments or another kind of a tensor.
    """
    tensor = torch.ones(SIZE)
    try:
        with OpCount() as ops, warnings.catch_warnings():
            warnings.simplefilter("ignore")
            value = getattr(tensor, name)
            if callable(value):
                value()
    except Exception:
        return False
    return ops.count == 0


def judge_census() -> list[str]:
    """Find each fact with no word, each one with two, and each word with no fact.

    An operator of ATen counts as a fact when its name runs no op.  Linear in the names.
    """
    operators = {name.split("::")[1].split(".")[0] for name in torch._C._dispatch_get_all_op_names()
                 if name.startswith("aten::")}
    facts = {name for name in dir(torch.Tensor) if name in operators and runs_no_op(name)}
    facts.update(*(table[FACTS_OF_A_TENSOR].split() for table in (TENSOR_NAMES, FUNCTION_NAMES)))
    judged = [name for table in (COMPARED, SAME) for text in table.values() for name in text.split()]
    judged += [*TENSOR_FACTS, *FACT_CALLS]
    problems = [f"{name} has no word.  Put it into TENSOR_FACTS or FACT_CALLS of replay_pins.py, or into a table of "
                f"this test when the plan compares it or when it cannot differ" for name in sorted(facts - set(judged))]
    problems += [f"{name} has two words" for name in sorted({name for name in judged if judged.count(name) > 1})]
    # is_pinned runs an op, and its result needs an accelerator, so no case of this test can show it.
    problems += [f"{name} is no fact of a tensor" for name in sorted(set(judged) - facts - {"is_pinned"})]
    return problems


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
    "_version by C code": ("FACTS_BY_C", "plain", "written", lambda tensor: FACTS_BY_C(tensor)),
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
    "_is_view": ("_is_view", "plain", "view", lambda tensor: tensor._is_view()),
    "_is_view by C code": ("_is_view", "plain", "view",
                           lambda tensor: next(iter(map(torch.Tensor._is_view, [tensor])))),
    "is_inference": ("is_inference", "plain", "inference", lambda tensor: tensor.is_inference()),
    "torch.is_inference": ("is_inference", "plain", "inference", lambda tensor: torch.is_inference(tensor)),
    "_dispatch_keys": ("_dispatch_keys", "plain", "inference", lambda tensor: torch._C._dispatch_keys(tensor)),
    "_dispatch_key_set": ("_dispatch_key_set", "plain", "inference",
                          lambda tensor: torch._C._dispatch_key_set(tensor)),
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
    names = TENSOR_FACTS.keys() | FACT_CALLS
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

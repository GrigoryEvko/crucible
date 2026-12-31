"""What a forward can ask of a tensor in a replay: the known names, each with its reason, and the refused ones.

A replay runs no Python of the forward.  A name that a forward asks of a tensor
keeps its meaning in a replay when an op runs, when the plan compares the fact
(TensorPlace of crucible_fallback.cpp), or when the answer is the same for each
tensor.  The plan compares the facts of each tensor that an op takes, and of each
tensor that the program holds and that the forward asked (compared_names).  These
are the known names.  The prepare refuses a forward that asks for each other name
(ForwardTrace of replay_pins.py), so a name that a new PyTorch adds needs no list
to be refused.

The same holds for a function of C of torch that takes a tensor, also in a list or
after another argument.  The signature that pybind11 writes tells if it can take
one, and a function with no signature counts as one that can (KNOWN_FUNCTIONS).

The refused names here give the log a better text than "not known":

    HOST_READS       the numbers, the memory or the address of a tensor
    FACT_CALLS       a fact that a method or a function gives
    TENSOR_FACTS     a fact that a field gives
    AUTOGRAD_CALLS   a part of autograd that a replay does not run

test_tensor_facts.py runs each known name, and it calls a forward for each
refused one.
"""

from __future__ import annotations

import functools
from collections.abc import Callable
from typing import NamedTuple

import torch

# The known names of torch.Tensor, by the reason.  Each name of an operator of
# ATen is a known one too, because it runs its op (is_known_tensor_name).
KNOWN_NAMES = {
    "an op runs under the name of another operator, or Python finds no operand":
        "H T __abs__ __add__ __delitem__ __div__ __eq__ __floordiv__ __ge__ __getitem__ __gt__ __iadd__ __idiv__ "
        "__ifloordiv__ __imod__ __imul__ __invert__ __ipow__ __isub__ __iter__ __itruediv__ __le__ __lt__ __matmul__ "
        "__mod__ __mul__ __ne__ __neg__ __pos__ __pow__ __radd__ __rand__ __rdiv__ __reversed__ __rfloordiv__ "
        "__rlshift__ __rmatmul__ __rmod__ __rmul__ __ror__ __rpow__ __rrshift__ __rsub__ __rtruediv__ __rxor__ "
        "__setitem__ __sub__ __truediv__ bfloat16 bool byte cdouble cfloat char cpu cuda double float half int ipu "
        "long lu module_load mtia new_tensor short to_sparse_coo type unique xpu",
    "aten::item runs, and the scan of the prepare refuses it":
        "__bool__ __complex__ __contains__ __float__ __format__ __index__ __int__ __long__ __nonzero__",
    "a host read runs inside, and the trace sees that name":
        "__array__ __cuda_array_interface__ __deepcopy__ __reduce_ex__ __repr__ __setstate__ _reduce_ex_internal "
        "is_shared share_memory_ storage_type",
    "the identity of the object, whose forms the trace sees": "__hash__",
    "another tensor object, whose bytes a later call reads":
        "__array_wrap__ __new__ _dtensor__new__ _make_subclass _make_wrapper_subclass as_subclass new",
    "a method that only raises an error in PyTorch 2.16": "cholesky eig lstsq qr solve symeig",
    "a part of the class":
        "__annotate_func__ __array_priority__ __class__ __dict__ __dir__ __dlpack_c_exchange_api__ __doc__ "
        "__firstlineno__ __init_subclass__ __module__ __static_attributes__ __subclasshook__ __torch_dispatch__ "
        "__torch_function__ _clear_non_serializable_cached_data _fix_weakref",
    "the plan compares the device":
        "__dlpack_device__ device get_device is_cpu is_cuda is_ipu is_maia is_meta is_mps is_mtia is_vulkan is_xla "
        "is_xpu",
    "the plan compares the element type": "dtype element_size is_complex is_floating_point is_signed itemsize",
    "the plan compares the sizes, the strides and the offset":
        "__len__ dim dim_order is_contiguous nbytes ndim ndimension nelement numel shape size storage_offset stride",
    "the plan compares the negative and the conjugate bit": "is_conj is_neg",
    "the plan compares the gradient state": "is_leaf requires_grad",
    # Each other kind has no place (TensorKind of tensor_kind.h).
    "the plan compares the kind of the tensor":
        "_has_symbolic_sizes_strides _is_zerotensor _python_dispatch is_mkldnn is_nested is_quantized is_sparse "
        "is_sparse_csr layout",
    "Python cannot set the name of a tensor": "name",
    "a constant of the class": "is_distributed volatile",
    "the tensor itself for a tensor that is so already, and an op for each other one":
        "conj conj_physical contiguous flatten positive real resolve_conj resolve_neg to to_dense",
    "a write of the gradient state, which no plan holds": "detach_ requires_grad_",
    "Python finds no operand of integers":
        "__and__ __iand__ __ilshift__ __ior__ __irshift__ __ixor__ __lshift__ __or__ __rshift__ __xor__",
}

# The known functions of C of torch that can take a tensor, by the reason.  Each
# function with the name of an operator of ATen is a known one too.
#
# Four of them have no signature: __instancecheck__, _set_grad_enabled,
# _log_api_usage_once and set_eval_frame.  test_tensor_facts.py calls each one
# with a tensor alone, in a list, a tuple and a dict, before and after another
# argument, and by a keyword.  The first one tells the class of the object, and
# the one of a class such as torch.FloatTensor also the element type, which the
# plan compares for the first argument of a call.  The other three raise an error
# for each form, so they give no fact.
KNOWN_FUNCTIONS = {
    "an op runs under the name of another operator": "dsmm hsmm saddmm spmm",
    "the tensor itself, or an op": "as_tensor asarray",
    "the plan compares the fact":
        "_any_requires_grad _dispatch_isTensorSubclassLike _get_tensor_metadata _has_storage "
        "_is_cow_tensor _is_fake_tensor _maybe_get_fake_mode _non_sym_sizes _parse_to",
    "the class of an object":
        "__instancecheck__ _has_torch_function _has_torch_function_unary _has_torch_function_variadic",
    "a mode of the thread, which the plan compares": "_set_grad_enabled",
    "a text for the log of PyTorch": "_log_api_usage_once",
    "a hook of torch.compile": "set_eval_frame",
}

# The known functions that give a fact which the plan compares.
FACT_FUNCTIONS = frozenset(KNOWN_FUNCTIONS["the plan compares the fact"].split())

# The methods and the functions that give the numbers, the memory or the address
# of a tensor to Python and run no op of the dispatcher, so the scan of the
# prepare cannot see them.  Tensor.item() runs an op, and the scan names it.
#
# apply_, map_ and map2_ give each number of a tensor to a Python function, and
# they write the numbers of the function into the tensor.  _is_alias_of,
# _overlaps and _any_output_is_alias_to_input_or_output compare the addresses of
# tensors.
#
# A library that takes a tensor by the DLPack protocol, such as
# numpy.from_dlpack, asks the tensor for __dlpack__ from C.  The method then calls
# _to_dlpack, or _to_dlpack_versioned for a library that asks for version 1.0 of
# the protocol.
HOST_READS = frozenset({"tolist", "numpy", "data_ptr", "const_data_ptr", "storage", "untyped_storage",
                        "_typed_storage", "__dlpack__", "to_dlpack", "_to_dlpack", "_to_dlpack_versioned",
                        "__array_interface__", "apply_", "map_", "map2_", "_pickle_save", "_save_parameters",
                        "_data_address", "_storage_address", "_storage_id", "_tensor_impl_raw_handle",
                        "_tensors_data_ptrs_at_indices_equal", "_is_alias_of", "_overlaps",
                        "_any_output_is_alias_to_input_or_output"})

# The methods and the functions that give a fact of a tensor which a plan does
# not compare.  They run no op, and two tensors of one place (TensorPlace of
# crucible_fallback.cpp) can differ in each of them.  is_pinned runs an op, and
# its result needs an accelerator.
FACT_CALLS = frozenset({"_is_view", "is_inference", "_dispatch_keys", "_dispatch_key_set", "_use_count", "is_pinned"})

# The methods that give a tensor to autograd.  A replay runs none of them.
AUTOGRAD_CALLS = frozenset({"backward", "register_hook", "register_post_accumulate_grad_hook", "reinforce",
                            "retain_grad"})


class TensorFact(NamedTuple):
    """One field of a tensor that a replay does not compare.

    text names the fact for a person.  has_fact tells whether a tensor has the
    fact at all.  The place of a tensor holds that answer when has_fact is not
    the preset one, so a forward can ask for the fact of a tensor that has
    none.
    """

    text: str
    has_fact: Callable[[torch.Tensor], bool] = lambda _tensor: True


def _has_node(tensor: torch.Tensor) -> bool:
    """True for a tensor with a node of the gradient, which the place of a tensor holds as HAS_GRAD_FN.  The read runs
    no __getattribute__ of the class of the tensor, and no __torch_function__ of it and of a mode."""
    with torch._C.DisableTorchFunction():
        return torch._C.TensorBase.grad_fn.__get__(tensor) is not None


# The fields of a tensor that a plan does not compare, by the name that reads
# them.
TENSOR_FACTS = {
    "grad": TensorFact("the gradient"),
    "_grad": TensorFact("the gradient"),
    "grad_dtype": TensorFact("the element type of the gradient"),
    "_has_grad_dtype_override": TensorFact("the element type of the gradient"),
    "retains_grad": TensorFact("the state of the gradient"),
    "_backward_hooks": TensorFact("the hooks"),
    "_post_accumulate_grad_hooks": TensorFact("the hooks"),
    "_version": TensorFact("the count of the writes"),
    "_cdata": TensorFact("the address of the object"),
    "_base": TensorFact("the base"),
    "_view_func": TensorFact("the function of a view"),
    "_view_func_unsafe": TensorFact("the function of a view"),
    "_rev_view_func_unsafe": TensorFact("the function of a view"),
    "__weakref__": TensorFact("the weak references"),
    "grad_fn": TensorFact("the node of the gradient", _has_node),
    "_grad_fn": TensorFact("the node of the gradient", _has_node),
    "output_nr": TensorFact("the node of the gradient", _has_node),
}


@functools.cache
def refused_names() -> frozenset[str]:
    """Each refused name of a tensor and of a function that takes one."""
    return HOST_READS | FACT_CALLS | AUTOGRAD_CALLS | TENSOR_FACTS.keys()


@functools.cache
def compared_names() -> frozenset[str]:
    """Each known name whose answer is a fact that the plan compares, for a tensor of the call and for one that the
    program holds.  No op runs for such a name, or none for a tensor that has the asked fact already.  data gives
    another object with the same facts."""
    return frozenset(name for reason, names in KNOWN_NAMES.items() for name in names.split()
                     if reason.startswith(("the plan compares", "the tensor itself"))) | {"data", "type", "type_as"}


_LISTED_NAMES = frozenset(name for names in KNOWN_NAMES.values() for name in names.split()) - refused_names()
_LISTED_FUNCTIONS = frozenset(name for names in KNOWN_FUNCTIONS.values() for name in names.split()) - refused_names()
# The names that is_silent_name knows as silent so far.  No PyTorch has more of them than names of operators.
_SILENT_NAMES = set(_LISTED_NAMES - compared_names())


@functools.lru_cache(maxsize=4096)
def _is_operator(name: str) -> bool:
    """True for the name of an operator of ATen, such as add for aten::add.Tensor.

    A forward asks for some tens of names.  The list of each overload of each operator takes 5 ms.  The dispatcher finds an
    operator only by its name and its overload together, in some 2 us, and most operators have one with no name of an
    overload.  _dispatch_has_kernel looks it up with no error for an unknown one.  For another name the table of torch.jit
    gives the overloads, in some 20 us, also for some names that are no operator of the dispatcher, such as append.  So the
    dispatcher tells about each overload.
    """
    if not (name.isascii() and name.isidentifier()):
        # Each operator has a name of ASCII letters, and PyTorch reads another text with an error of its own.
        return False
    try:
        if torch._C._dispatch_has_kernel(f"aten::{name}"):
            return True
    except RuntimeError:
        # PyTorch reads the name with the parser of its schemas, which refuses its own words, such as None.  The same parser
        # reads the schema of each operator, so none has such a name.
        return False
    _, overloads = torch._C._jit_get_operation(f"aten::{name}")
    return any(torch._C._dispatch_has_kernel(f"aten::{name}.{overload}") for overload in overloads or () if overload)


@functools.lru_cache(maxsize=4096)
def is_known_tensor_name(name: str) -> bool:
    """True for a name that a forward can ask of a tensor in a replay."""
    return name in _LISTED_NAMES or (name not in refused_names() and _is_operator(name))


@functools.lru_cache(maxsize=4096)
def is_known_function(name: str) -> bool:
    """True for the name of a function of C of torch that a forward can give a tensor to in a replay."""
    return name in _LISTED_FUNCTIONS or (name not in refused_names() and _is_operator(name))


def is_silent_name(name: str) -> bool:
    """True for a known name whose answer needs no compare."""
    if name not in _SILENT_NAMES:
        if name in compared_names() or not is_known_tensor_name(name):
            return False
        _SILENT_NAMES.add(name)
    return True


def silent_names() -> frozenset[str]:
    """The names that is_silent_name knows as silent so far, of which the reader of names tells nobody.  It tells the trace
    of each other name, and the trace asks is_silent_name."""
    return frozenset(_SILENT_NAMES)

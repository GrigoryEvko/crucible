#!/usr/bin/env python3
"""A replay gives the bits of the eager forward on inputs that differ from the warm-up, or the prepare refuses it.

The first follows of a plan compare a replay with the eager forward on the
inputs of the warm-up.  Inputs of zeros, of ones or of small numbers can give
equal bits for a plan that is wrong.  So each case warms a plan on one input,
then calls the forward on another one, and compares the bits with a forward
outside of a session.  A case states if its forward replays, or the outcome of
the prepare that refuses it.  A refused forward runs eagerly.

    base after view     a forward reads a tensor after it made a view of it,
                        such as relu(x.t()).t() - x, or a transpose with a
                        residual.  Each view of a storage is a value of its
                        own, so a view does not take the place of its base
    view of a view      the same for a slice, a transpose of the slice, and the
                        slice again
    in place            an op that writes a view in place writes the bytes of
                        its base, and an out= argument takes the result
    own argument        contiguous of a contiguous tensor gives its argument
    element type        a view of the bytes as another element type
    changed view        t_ and squeeze_ change the view of their own argument,
                        so the prepare refuses them with ARGUMENT_KIND
    returned value      a forward returns an activation and not the result of
                        its last op, or a view that it made earlier.  The
                        replay gives the value that the forward returned
    returned argument   a forward returns its argument.  The replay gives the
                        same object back, also after an op made a view with the
                        sizes and the strides of the argument
    link to autograd    a forward returns a view of the argument or of the
                        weight, a leaf that requires a gradient, or a tensor
                        with a graph.  A replay gives no tensor with a link to
                        autograd or to a tensor of the caller, so the prepare
                        refuses them with OUTPUT
    base of a view      a forward returns a view of a tensor that it made.  The
                        result of the replay has a base of the same sizes, and
                        a later write with a gradient raises the error of eager.
                        A new tensor of an op that makes a view inside, such as
                        stack, has no base.  Eager permits the write into a view
                        that the forward made with grad mode on, so the prepare
                        refuses such a result with OUTPUT
    own inference mode  a forward returns a tensor that it made under an
                        inference mode of its own, or a plain one under the mode
                        of its caller.  A replay gives a tensor of the mode of
                        the caller, so the prepare refuses both with OUTPUT.  A
                        later write into the result raises the error of eager
    unknown result      a parameter and a tensor that the module kept are no
                        known value of the region, so the prepare refuses them
                        with OUTPUT.  A tuple of two values of the region
                        replays (test_result_forms.py)
    ops of the script   ops between two forwards make the Vigil diverge.  The
                        plan holds no part of the Vigil, so the next call
                        replays
    place               an argument with another size, with a dimension more,
                        with other strides, with a storage offset or with
                        another element type gives BINDING after a plan for a
                        plain argument
    value bits          an argument with the negative or the conjugate bit
                        after a plan for an argument without it gives BINDING.
                        A forward that makes a conjugate view and gives it to
                        an elementwise kernel is refused with ARGUMENT_KIND,
                        because the kernel at the CPU key does not apply the
                        bit.  A linear layer applies the bit of its argument
    modes               a call under a mode of __torch_function__ or of
                        __torch_dispatch__, under the fake mode of C++, under
                        the default device, with an argument of a subclass or a
                        parameter that takes the class of a subclass runs
                        eagerly.  A mode keeps the plan, so the next call
                        without it replays
    write               a write in place into a parameter between two calls.  A
                        replay reads the live bytes, so it sees the write also
                        for a parameter that tracks no version: one of
                        inference mode, and one that got new data outside of it
    table               a buffer keeps its object, and one fact of it changes:
                        its storage, its offset, its strides, its sizes, its
                        rank, its element type, a value bit, its gradient state,
                        its tangent, or that it shares its bytes up to a write.
                        Each one gives BINDING.  A replay also reads the buffer
                        in a list, as two arguments of one op, beside a view
                        with its sizes, and when the forward returns it
    number              a Python number that changes after the recording and
                        before the verified forward.  The replay takes the
                        number of the verified forward
    size of values      a forward that scales by the count of a nonzero, by
                        the count of a unique, or that selects with a mask.
                        The sizes depend on values, so the prepare refuses the
                        op with DYNAMIC_SHAPE
    gradient state      a forward that branches on x.requires_grad, and a call
                        with a tangent of forward-mode differentiation, give
                        BINDING after a plan for a plain argument.  So does a
                        view whose base changes its gradient state
    gradient request    torch.matmul takes another path for a table that
                        requires a gradient, and the two paths round in two
                        ways.  A weight, its detached alias and its views each
                        have a request of their own.  A replay gives each op the
                        request of eager, also after the weight froze, for an
                        alias that no op made, and for a tensor that the forward
                        made with grad mode on.  The prepare refuses a view whose
                        base began to ask after the op of the view, and an
                        argument that asks only for a while, with BINDING.
                        A write in place with grad mode on and detach_ change the
                        request of a tensor.  An earlier name of its bytes keeps
                        the one that it had.
                        An op that gives a table back leaves the request of the
                        table alone.  The storage of a weight ends as soon as the
                        weight gets other data, also when the forward reads
                        weight.data
    grad mode of an op  the kernel of an LSTM layer reads the grad mode itself
                        and takes another path, with other bits, when the mode is
                        on.  One forward turns the mode on around such a layer, and
                        another one around one of its three calls.  A replay gives
                        each op the mode of eager, also after the forward changed
                        the mode, and the thread has its own mode after the call.
                        multiply_ with grad mode on, which writes into a table that
                        already requires a gradient, replays too.  A forward that
                        returns a product of grad mode replays as soon as it turns
                        the mode off, with a result that requires no gradient
    identity            a forward that branches on x is y, called with one
                        tensor for two arguments, gives BINDING
    object              a forward that branches on an attribute that Python
                        code gave its argument, or on the class of its
                        argument, gives BINDING
    kernel error        an index past the end in a replay.  The caller gets the
                        IndexError of the eager forward
    release             a replay frees each tensor after its last op.  An op with
                        two results gives each one to the op that reads it, and
                        a result that no op reads goes right away
    life of weights     a plan holds each weight, and it gives them back with
                        the model and with the session
    text and device     a gelu with none and with tanh, a division with a
                        rounding and with none, positions that the forward
                        makes on a device, and a clamp with one of its two
                        optional tensors
    lists of tensors    a cat, a stack, a split and a chunk, a write into an
                        element of a list that an op gave, and a write at an
                        index whose list starts with None.  The storage of an
                        argument in a list ends with its last name in the program
    many tensors        an op with 14 tensors, an op with eight results, the op
                        of an encoder layer, and an op with 32 tensors.  A plan
                        takes no op with more tensors, so the prepare refuses it
                        with HIDDEN_TENSOR
    attention           an attention with a dropout of 0 has the tag of a random
                        op and draws nothing, so it replays, also with a mask
    kinds of tensors    a sparse and a quantized argument give BINDING, and a
                        call through torch.vmap gives DISPATCH_STATE.  Two
                        arguments that are views of one storage replay
    key                 the ops _philox_uniform_ and its family draw from a key,
                        a tensor of the element type uint64, which the record
                        does not name.  So the prepare refuses the forward, and
                        another key gives the numbers of eager
    convolution         PyTorch picks the kernel of a convolution by the sizes
                        and the flags of each call: oneDNN, or a matrix product
                        when oneDNN is off.  A replay takes the kernel of eager
    no element          a tensor with no element has no address and no slot.  A
                        forward starts a cat with one, takes a slice of no
                        column, or reads two of them with other sizes.  An
                        argument, a buffer and a result can have no element too.
                        A buffer that gets rows in place ends the plan, also
                        beside another tensor with its view: one that an op
                        makes, a buffer, a parameter or an argument
                        The prepare refuses a forward that returns one, with
                        OUTPUT, and one that gives one a size or reads the storage
                        behind one, with ARGUMENT_KIND
    data of Python      torch.tensor and new_tensor make a tensor whose bytes no op
                        writes, so the plan holds a copy of it.  The prepare
                        refuses a forward that writes one in place, with
                        MUTATES_INPUT, one that returns one, with OUTPUT, and a
                        tensor of as_tensor, with BINDING
    flags of kernels    deterministic kernels, the count of the threads and
                        oneDNN are flags that a kernel reads at each call, so
                        a replay under another flag gives the bits of eager

Usage:
    python test_replay_values.py

Exit 0 when each check passes, 1 otherwise.
"""

from __future__ import annotations

import contextlib
import gc
import logging
import sys
import weakref
from collections.abc import Callable, Iterator
from pathlib import Path
from typing import Any, NamedTuple

# A caller starts this file by its path, so the vessel directory is not always
# on the import path.
sys.path.insert(0, str(Path(__file__).resolve().parent))

import torch  # noqa: E402
import torch.nn as nn  # noqa: E402
from torch._subclasses.fake_tensor import CppFakeTensorMode  # noqa: E402
from torch.autograd import forward_ad  # noqa: E402
from torch.multiprocessing.reductions import StorageWeakRef  # noqa: E402
from torch.overrides import TorchFunctionMode  # noqa: E402
from torch.utils._python_dispatch import TorchDispatchMode  # noqa: E402

from crucible_native import CrucibleNative, ReplayFollow, ReplayOutcome, same_bits  # noqa: E402

# One intra-op thread and one inter-op thread, so the replay and the eager
# forward run the same kernels in the same order.
torch.set_num_threads(1)
torch.set_num_interop_threads(1)

SEED = 42
# A place where a program keeps a tensor that no walk of the pins finds.
LOG = logging.getLogger("a program with empty tensors")
# The most iterations of a loop before its region must replay.
MAX_ITERATIONS = 64

# The body of a forward: it takes a linear layer of WIDTH inputs and outputs,
# and the arguments of the forward, and it gives the result of the forward.
WIDTH = 8
Compute = Callable[..., Any]


class Net(nn.Module):
    """A module with one linear layer, whose forward is one function of this file."""

    def __init__(self, compute: Compute) -> None:
        """Keep the function of the forward and make the layer."""
        super().__init__()
        self.compute = compute
        self.lin = nn.Linear(WIDTH, WIDTH)

    def forward(self, *arguments: torch.Tensor) -> Any:
        """Return the result of the function on the layer and the arguments."""
        return self.compute(self.lin, *arguments)


def base_after_view(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Read the source after a transpose of it."""
    return torch.relu(source.t()).t() - source


def square_base_after_view(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Subtract a square source from its transpose, so no size shows a wrong tensor."""
    return torch.relu(source.t()) - source


def transpose_with_residual(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Run the layer on the transpose, and add the source."""
    return lin(source.transpose(1, 2)).transpose(1, 2) + source


def two_views(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Take two columns of one activation."""
    activation = lin(source)
    return activation.select(1, 0) - activation.select(1, 7)


def view_of_view(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Read a slice after a transpose of the slice."""
    part = source[1:]
    return torch.relu(part.t()).t() - part * 2.0


def write_through_view(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Write a half of an activation in place, and read the whole."""
    activation = lin(source)
    activation[:, :4].mul_(3.0)
    return activation + 1.0


def read_view_after_write(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Write an activation in place after a transpose of it, and read the transpose."""
    activation = lin(source)
    turned = activation.t()
    activation.relu_()
    return turned * 2.0


def write_out_argument(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Give the result of an add to the out argument, which is an input too."""
    activation = lin(source)
    torch.add(activation, source, out=activation)
    return activation * 2.0


def give_own_argument(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Read an activation through contiguous, which gives its argument, and through its own name."""
    activation = lin(source)
    return torch.relu(activation.contiguous()) - activation


def read_as_other_type(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Read an activation as numbers and as the integers of its bits."""
    activation = lin(source)
    return torch.relu(activation) - (activation.view(torch.int32) & 1)


def transpose_in_place(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Transpose an activation in place after a view of it."""
    activation = lin(source)
    turned = activation.view(4, WIDTH)
    activation.t_()
    return turned - torch.relu(activation).t()


def squeeze_in_place(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Take a dimension of an activation out in place."""
    activation = lin(source).unsqueeze(0)
    activation.squeeze_(0)
    return torch.relu(activation) - source


def return_before_last_op(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Return an activation after an op whose result nobody reads."""
    activation = lin(source) * 100.0
    activation.clamp(-9.0, 9.0)
    return activation


def return_earlier_view(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Return a view of an activation that a later op writes in place."""
    activation = lin(source)
    turned = activation.t()
    activation.mul_(3.0)
    return turned


def return_flat(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Return an activation as one row, as a loss reads it."""
    return (lin(source) * 2.0).view(-1)


def return_view_of_flat(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Return a view of a view of an activation."""
    return (lin(source) * 2.0).reshape(-1).view(2, -1)[0].unsqueeze(0)


def return_base_of_view(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Return an activation, of which an op reads a view."""
    activation = lin(source) * 2.0
    return activation + activation.view(-1)[0]


def return_after_view(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Return the tensor that a view reads, and not the view."""
    activation = lin(source) * 2.0
    activation.view(-1).tanh()
    return activation


def return_written_view(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Return a view of an activation that a later op writes in place."""
    return (lin(source) * 2.0).view(-1).relu_()


def return_stack(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Return a new tensor of an op whose kernel makes a view inside."""
    activation = lin(source)
    return torch.stack((activation, activation))


def return_repeat(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Return a new tensor of an op whose kernel writes into views of it."""
    return lin(source).repeat(2, 1)


def return_view_with_gradient(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Return a view that the forward made with grad mode on, of a tensor that requires no gradient."""
    activation = lin(source) * 2.0
    with torch.enable_grad():
        return activation.view(-1)


def return_chunk_with_gradient(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Return one of two views that one op made with grad mode on."""
    activation = lin(source) * 2.0
    with torch.set_grad_enabled(True):
        return activation.chunk(2)[1]


def return_view_after_gradient(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Read a view that the forward made with grad mode on, and return a view of it that the mode of the caller made."""
    activation = lin(source) * 2.0
    with torch.enable_grad():
        row = activation.view(-1)
    return row[1:]


def return_tuple(lin: nn.Module, source: torch.Tensor) -> tuple[torch.Tensor, torch.Tensor]:
    """Return two tensors."""
    activation = lin(source) * 2.0
    return activation, activation.relu()


def return_parameter(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Return the weight of the layer."""
    (lin(source) * 2.0).relu()
    return lin.weight


def return_argument(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Return the argument, which the layer views inside, so the argument is a value that the region knows."""
    (lin(source) * 2.0).relu()
    return source


def return_argument_after_equal_view(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Return the argument after an op read another tensor object with the same storage, sizes and strides."""
    (lin(source.view(source.size())) * 2.0).relu()
    return source


def return_view_of_argument(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Return a view of the argument that an op of the forward made."""
    (lin(source) * 2.0).relu()
    return source[:, :4]


def return_view_of_weight(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Return a view of the weight, as a table of positions does for the length of its argument."""
    (lin(source) * 2.0).relu()
    return lin.weight[:source.size(0)]


def return_leaf(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Return a leaf for a later gradient, as a search over a latent value does."""
    return (lin(source) * 2.0).relu().requires_grad_()


def return_graph(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Return a tensor with a graph of autograd, although the caller turned grad mode off."""
    with torch.enable_grad():
        return (lin(source) * 2.0).relu()


def return_from_inference(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Return a tensor that the forward made under an inference mode of its own."""
    with torch.inference_mode():
        return (lin(source) * 2.0).relu()


def return_after_inference(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Read a tensor of an own inference mode, and return a plain tensor."""
    with torch.inference_mode():
        activation = lin(source) * 2.0
    return activation.relu()


def return_out_of_inference(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Return a plain tensor that the forward made with inference mode off, also under one of the caller."""
    lin(source).relu()
    with torch.inference_mode(mode=False):
        return (torch.ones(4, WIDTH) * 2.0).relu()


def return_unviewed_argument(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Return the argument after elementwise ops alone, which make no view of it."""
    torch.tanh(torch.exp(source * 2.0) + 1.0).relu()
    return source


# The tensor that return_kept_tensor returns: the value of a forward on ones,
# which judge_case makes before the session.
KEPT: dict[str, torch.Tensor] = {}


def return_kept_tensor(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Return a tensor that an earlier call made, whose bits are the bits of this call on the warm-up."""
    activation = lin(source) * 2.0
    return KEPT.get("kept", activation)


def run_ops_of_script(_model: Net) -> None:
    """Run ops between two forwards, as a script does.  The Vigil then diverges and replays no region for a time."""
    torch.ones(WIDTH).clone().mul_(2.0)


def scale(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Run elementwise ops alone, whose kernels do not apply the negative or the conjugate bit."""
    return torch.exp(source * 2.0) + source * 3.0 + 1.0


def conjugate_inside(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Give a conjugate view of an activation to elementwise kernels."""
    activation = source * 2.0
    return torch.exp(activation.conj()) + activation


# The number that scale_by_knob reads.
KNOB = {"scale": 2.0}


def scale_by_knob(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Scale the argument by the number of KNOB, so an input of zeros gives the same bits for each number."""
    return torch.tanh(torch.relu(source) * KNOB["scale"]) * 2.0 + 1.0


def triple_knob(_model: Net) -> None:
    """Give KNOB the number 3."""
    KNOB["scale"] = 3.0


def scale_by_count(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Scale by the count of the positive elements, which the forward reads as a size of nonzero."""
    count = torch.relu(source).nonzero().size(0)
    return torch.tanh(torch.exp(source) * count) + 1.0


def scale_by_unique(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Scale by the count of the distinct elements."""
    count = torch.unique(torch.relu(source)).size(0)
    return torch.tanh(torch.exp(source) * count) + 1.0


def select_with_mask(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Scale by the count of the elements that a mask selects."""
    count = source[torch.relu(source) > 0].size(0)
    return torch.tanh(torch.exp(source) * count) + 1.0


def branch_on_gradient(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Take the number of a branch that reads requires_grad, which runs no op."""
    return torch.tanh(torch.exp(source) * (3.0 if source.requires_grad else 2.0)) + 1.0


def branch_on_identity(lin: nn.Module, source: torch.Tensor, other: torch.Tensor) -> torch.Tensor:
    """Take the number of a branch that reads the identity of the arguments, which runs no op."""
    return torch.tanh(torch.exp(source) * (3.0 if source is other else 2.0)) + other


def branch_on_attribute(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Take the number of a branch that reads an attribute that Python code gave the argument."""
    return torch.tanh(torch.exp(source) * (3.0 if getattr(source, "is_causal", False) else 2.0)) + 1.0


def branch_on_class(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Take the number of a branch that reads the class of the argument."""
    return torch.tanh(torch.exp(source) * (3.0 if isinstance(source, nn.Parameter) else 2.0)) + 1.0


def look_up(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Read rows of the weight by their index, so an index past the end raises an IndexError."""
    return torch.tanh(torch.relu(nn.functional.embedding(source, lin.weight)) * 2.0) + 1.0


def activate(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Run the layer and torch.relu, which the modes and the subclasses of this file change."""
    return torch.relu(lin(source)) * 2.0 + 1.0


class TanhFunctionMode(TorchFunctionMode):
    """A mode that runs tanh in place of torch.relu, above the dispatcher."""

    def __torch_function__(self, func: Any, types: Any, args: Any = (), kwargs: Any = None) -> Any:
        """Run tanh for torch.relu, and each other function as it is."""
        return torch.tanh(args[0]) if func is torch.relu else func(*args, **(kwargs or {}))


class TanhDispatchMode(TorchDispatchMode):
    """A mode that runs tanh in place of aten::relu, through a key of the dispatcher."""

    def __torch_dispatch__(self, func: Any, types: Any, args: Any = (), kwargs: Any = None) -> Any:
        """Run tanh for aten::relu, and each other operator as it is."""
        return torch.tanh(args[0]) if func is torch.ops.aten.relu.default else func(*args, **(kwargs or {}))


class DoubledTensor(torch.Tensor):
    """A tensor whose torch.relu gives two times the result."""

    @classmethod
    def __torch_function__(cls, func: Any, types: Any, args: Any = (), kwargs: Any = None) -> Any:
        """Double the result of torch.relu, and give each other function as it is."""
        result = super().__torch_function__(func, types, args, kwargs or {})
        return result * 2.0 if func is torch.relu else result


class DoubledParameter(nn.Parameter):
    """A parameter whose linear layer gives two times the result."""

    @classmethod
    def __torch_function__(cls, func: Any, types: Any, args: Any = (), kwargs: Any = None) -> Any:
        """Double the result of a linear layer, and give each other function as it is."""
        with torch._C.DisableTorchFunctionSubclass():
            result = func(*args, **(kwargs or {}))
        return result * 2.0 if func is nn.functional.linear else result


def join_parts_to_empty(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Join the parts of an activation to a tensor that starts with no element, as a cache of keys does."""
    kept = torch.zeros(0)
    for part in lin(source).split(2):
        kept = torch.cat([kept, part])
    return kept * 2.0


def read_two_empty(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Read two tensors with no element that differ in their sizes alone, so no address tells them apart."""
    wide, deep = torch.zeros(0, 3), torch.zeros(3, 0)
    return lin(source) + torch.cat([wide, torch.ones(1, 3)]).sum() + torch.cat([deep, torch.ones(3, 2)], 1).sum()


def read_two_views_of_empty(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Join a tensor with no element after the op that gives its transpose, which has its storage and another view."""
    activation, empty = lin(source), torch.zeros(0, 4)
    flipped = empty.t()
    return torch.cat([empty, activation[:, :4]]).sum() + torch.cat([flipped, activation], dim=1)


def read_two_empty_types(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Read two tensors with no element of two element types, which decide the type of each result."""
    whole, real = torch.zeros(0, dtype=torch.int64), torch.zeros(0)
    kept = torch.cat([whole, torch.ones(2, dtype=torch.int64)]) // 2
    return lin(source) + kept.sum() + torch.cat([real, torch.ones(2)]).div(2.0).sum()


def join_empty_slice(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Join a slice of no column, whose storage has bytes, to the columns after it."""
    activation = lin(source)
    return torch.cat([activation[:, :0], activation[:, 2:], source[:, WIDTH:]], dim=1)


def write_empty_in_place(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Write a slice of no row in place."""
    activation = lin(source)
    activation[4:].mul_(3.0)
    return activation + 1.0


def read_storage_of_empty(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Read the storage behind a slice of no column, after an equal slice of another activation."""
    first, second = lin(source), torch.relu(source)
    part, other = first[:, :0], second[:, :0]
    return part.as_strided((4, WIDTH), (WIDTH, 1)) * 2.0 + other.sum()


def add_sum_of_second(lin: nn.Module, source: torch.Tensor, extra: torch.Tensor) -> torch.Tensor:
    """Add the sum of a second argument, which can have no element."""
    return lin(source) + extra.sum() + torch.zeros_like(extra).sum()


def join_two_arguments(lin: nn.Module, source: torch.Tensor, wide: torch.Tensor, deep: torch.Tensor) -> torch.Tensor:
    """Join two arguments with no element to other tensors, each along the axis that has no element."""
    activation = lin(source)
    return torch.cat([wide, activation]).sum() * 2.0 + torch.cat([deep, activation], dim=1)


def join_two_caches(lin: nn.Module, source: torch.Tensor, keys: torch.Tensor, values: torch.Tensor) -> torch.Tensor:
    """Join two arguments with one view of no element to an activation, as the first step of a cache of keys and values."""
    activation = lin(source)
    return torch.cat([keys, activation]) @ torch.cat([values, activation * 2.0]).t()


def sum_two_caches(lin: nn.Module, source: torch.Tensor, keys: torch.Tensor, values: torch.Tensor) -> torch.Tensor:
    """Add the sums of two arguments, each of any count of rows."""
    return lin(source) + keys[:1].sum() + values[:1].sum()


def add_sum_of_kept(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Add the sum of a buffer of the layer, which can have no element."""
    return lin(source) + lin.kept.sum()


def read_first_rows(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Read the rows of one of two buffers with one view, with no name that the forward asks of the buffer."""
    return lin(source) + lin.first[:1].sum()


def read_first_and_second(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Read the rows of a buffer, and then another one with its view."""
    return lin(source) + lin.first[:1].sum() + lin.second.sum()


def join_first(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Join a buffer to an activation, and then read another one with its view."""
    return torch.cat([lin.first, lin(source)]).sum(0) + lin.second.sum()


def make_before_first(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Make a tensor with the view of a buffer, and then read the buffer."""
    return lin(source) + torch.zeros(0, WIDTH).sum() + lin.first[:1].sum()


def slice_before_first(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Take a slice of an activation with the view of a buffer, and then read the buffer."""
    activation = lin(source)
    return activation + activation[:0].sum() + lin.first[:1].sum()


def read_none_and_first(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Read a parameter with the view of a buffer, and then the buffer."""
    return lin(source) + lin.none.sum() + lin.first[:1].sum()


def read_extra_and_first(lin: nn.Module, source: torch.Tensor, extra: torch.Tensor) -> torch.Tensor:
    """Read an argument with the view of a buffer, and then the buffer."""
    return lin(source) + extra.sum() + lin.first[:1].sum()


def read_first_and_extra(lin: nn.Module, source: torch.Tensor, extra: torch.Tensor) -> torch.Tensor:
    """Read a buffer, and then an argument with its view."""
    return lin(source) + lin.first[:1].sum() + extra[:1].sum()


def read_plain_after_made(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Make a tensor with the view of a plain attribute, and then read the attribute, which is no buffer."""
    return lin(source) + torch.zeros(0, WIDTH).sum() + lin.plain[:1].sum()


def read_logged_beside_unread(lin: nn.Module, source: torch.Tensor, unread: torch.Tensor) -> torch.Tensor:
    """Read a tensor that the walk of the pins does not find, beside an argument with its view that no op reads."""
    return torch.cat([LOG.empty, lin(source)]).sum(0)


def read_plain_and_second(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Read a buffer with the view of a plain attribute, and then the attribute."""
    return lin(source) + lin.second.sum() + lin.plain[:1].sum()


def return_empty(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Return a tensor with no element."""
    return lin(source)[:, :0]


def give_empty_a_size(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Give a tensor with no element the sizes of an activation, and copy the activation into it."""
    activation = lin(source)
    return torch.zeros(0).resize_(activation.shape).copy_(activation) * 2.0


def scale_by_data(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Use tensors from data of one element type and size, each of which dies before the next one, and a number."""
    activation = lin(source) * torch.tensor([2.0]) + torch.tensor([3.0])
    return (activation - source.new_tensor([4.0])) * torch.tensor(0.5)


def index_by_data(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Take rows and columns by tensors from data."""
    return lin(source).index_select(0, torch.tensor([3, 0, 2])).index_select(1, torch.tensor((1, 1, 5)))


def read_data_two_times(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Read a tensor from data and a view of it in more ops."""
    weights = torch.tensor([[1.0, 2.0], [3.0, 4.0]])
    return lin(source)[:, :2] @ weights + weights.t()[1] * weights.sum()


def join_to_empty_data(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Join parts to a tensor from an empty list, as a cache of keys does before its first part."""
    kept = torch.tensor([], dtype=source.dtype, device=source.device)
    for part in lin(source).split(2):
        kept = torch.cat([kept, part])
    return kept


def write_data_in_place(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Write a tensor from data in place."""
    return lin(source) * torch.tensor([2.0]).add_(source.sum())


def require_gradient_of_data(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Use a tensor from data that asks for a gradient, under no_grad."""
    return lin(source) * torch.tensor([2.0], requires_grad=True)


def move_data(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Give a tensor from data the bytes of a tensor that the walk of the pins does not find."""
    made = torch.tensor([[2.0] * WIDTH])
    made.data = LOG.row
    return torch.cat([made, lin(source)]).sum(0)


def return_data(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Return a tensor from data beside an op."""
    lin(source)
    return torch.tensor([2.0])


def return_view_of_data(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Return a view of a tensor from data."""
    lin(source)
    return torch.tensor([2.0, 3.0])[:1]


def scale_as_tensor(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Use a tensor of as_tensor."""
    return lin(source) * torch.as_tensor([2.0])


def index_by_list(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Take rows by a list, beside a tensor from data."""
    return lin(source)[[0, 2]] * torch.tensor([2.0])


def make_net_with_logged_row(compute: Compute) -> Net:
    """Make a net beside a row on a logger, where the walk of the pins finds no tensor."""
    LOG.row = torch.ones(1, WIDTH)
    return Net(compute)


def make_net_with_empty(compute: Compute) -> Net:
    """Make a net whose layer has a buffer with no element."""
    net = Net(compute)
    net.lin.register_buffer("kept", torch.zeros(0, WIDTH))
    return net


def read_second_rows(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Read the rows of the second one of two buffers."""
    return lin(source) + lin.second[:1].sum()


def read_plain_rows(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Read the rows of a plain attribute, which is no buffer."""
    return lin(source) + lin.plain[:1].sum()


def read_logged_rows(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Read the rows of a tensor on a logger."""
    return torch.cat([LOG.empty, lin(source)]).sum(0)


def read_first_and_flipped(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Read a buffer and its transpose, which is a buffer too."""
    activation = lin(source)
    return torch.cat([lin.first, activation]).sum() + torch.cat([lin.flipped, activation.t()], dim=1)


def make_net_with_flipped_buffer(compute: Compute) -> Net:
    """Make a net whose layer has a buffer of no element and its transpose, which have one storage and two views."""
    net = Net(compute)
    whole = torch.zeros(0, WIDTH)
    net.lin.register_buffer("first", whole)
    net.lin.register_buffer("flipped", whole.t())
    return net


def make_net_with_shared_storage(compute: Compute) -> Net:
    """Make a net whose layer has two buffers with one storage and one view of no element."""
    net = Net(compute)
    whole = torch.zeros(0, WIDTH)
    net.lin.register_buffer("first", whole)
    net.lin.register_buffer("second", whole.view(0, WIDTH))
    return net


def make_net_with_shared_attribute(compute: Compute) -> Net:
    """Make a net whose layer has a buffer of no element, and a plain attribute and a tensor on a logger with its storage and
    its view."""
    net = Net(compute)
    whole = torch.zeros(0, WIDTH)
    net.lin.register_buffer("first", whole)
    net.lin.plain, LOG.empty = whole.view(0, WIDTH), whole.view(0, WIDTH)
    return net


def make_net_with_equal_views(compute: Compute) -> Net:
    """Make a net whose layer has two buffers, a parameter and a plain attribute with one view of no element."""
    net = Net(compute)
    net.lin.register_buffer("first", torch.zeros(0, WIDTH))
    net.lin.register_buffer("second", torch.zeros(0, WIDTH))
    net.lin.none = nn.Parameter(torch.zeros(0, WIDTH), requires_grad=False)
    net.lin.plain = torch.zeros(0, WIDTH)
    # The walk of the pins stops at a logger.
    LOG.empty = torch.zeros(0, WIDTH)
    return net


def resize_first(model: Net) -> None:
    """Give the first buffer rows in place."""
    model.lin.first.resize_(2, WIDTH).fill_(1.0)


def move_first(model: Net) -> None:
    """Give the first buffer the data of another tensor."""
    model.lin.first.data = torch.ones(2, WIDTH)


def resize_logged(_model: Net) -> None:
    """Give the tensor on the logger rows in place."""
    LOG.empty.resize_(2, WIDTH).fill_(1.0)


def move_logged(_model: Net) -> None:
    """Give the tensor on the logger the data of another tensor."""
    LOG.empty.data = torch.ones(2, WIDTH)


def resize_second(model: Net) -> None:
    """Give the second buffer rows in place."""
    model.lin.second.resize_(2, WIDTH).fill_(1.0)


def fill_kept(model: Net) -> None:
    """Put a buffer with elements in the place of the one with none."""
    model.lin.kept = torch.ones(2, WIDTH)


def make_net_with_table(compute: Compute) -> Net:
    """Make the module with a buffer that has the first rows of a longer storage, and that is no view of a tensor."""
    net = Net(compute)
    numbers = torch.randn((WIDTH + 1) * WIDTH)
    net.lin.register_buffer("table", torch.empty(0).set_(numbers, 0, (WIDTH, WIDTH), (WIDTH, 1)))
    return net


def make_net_with_recurrent(compute: Compute) -> Net:
    """Make the module with an LSTM layer, whose kernel reads the grad mode itself (judge_paths_of_recurrent)."""
    net = Net(compute)
    net.lin.recurrent = nn.LSTM(WIDTH, WIDTH)
    net.lin.has_grad_mode = True
    return net


def make_net_with_quiet_recurrent(compute: Compute) -> Net:
    """Make the same module with the knob of run_recurrent_with_knob turned to no gradient."""
    net = make_net_with_recurrent(compute)
    net.lin.has_grad_mode = False
    return net


def make_net_with_frozen_recurrent(compute: Compute) -> Net:
    """Make the same module with an LSTM layer whose weights require no gradient."""
    net = make_net_with_recurrent(compute)
    net.lin.recurrent.requires_grad_(False)
    return net


def make_net_with_rows_as_table(compute: Compute) -> Net:
    """Make the module with a buffer that is a view of a longer tensor."""
    net = Net(compute)
    net.lin.register_buffer("table", torch.randn(WIDTH + 1, WIDTH)[1:])
    return net


def make_net_with_asking_table(compute: Compute) -> Net:
    """Make the module with a buffer that requires a gradient and that is no view of a tensor."""
    net = make_net_with_table(compute)
    net.lin.table.requires_grad_()
    return net


def make_net_with_asking_rows(compute: Compute) -> Net:
    """Make the module with a buffer that is a view and that requires a gradient, while its base requires none."""
    net = make_net_with_rows_as_table(compute)
    net.lin.table.requires_grad_()
    return net


def make_net_with_complex_table(compute: Compute) -> Net:
    """Make the module with a complex buffer."""
    net = Net(compute)
    net.lin.register_buffer("table", torch.randn(WIDTH, WIDTH, dtype=torch.complex64))
    return net


def make_net_with_made_table(compute: Compute) -> Net:
    """Make the module with a buffer that an op with a gradient function gave."""
    net = Net(compute)
    with torch.enable_grad():
        net.lin.register_buffer("table", torch.randn(WIDTH, WIDTH).requires_grad_() * 2.0)
    return net


def give_table(make_data: Callable[[torch.Tensor], torch.Tensor]) -> Callable[[Net], None]:
    """Return a change that gives the table other data, which make_data makes of its data."""
    def change(model: Net) -> None:
        """Give the table the data."""
        model.lin.table.data = make_data(model.lin.table.data)
    return change


def view_table(sizes: tuple[int, ...], strides: tuple[int, ...], offset: int = 0) -> Callable[[Net], None]:
    """Return a change that gives the table another view of its own storage."""
    return give_table(lambda data: data.as_strided(sizes, strides, offset))


def ask_gradient_of_table(model: Net) -> None:
    """Make the table require a gradient."""
    model.lin.table.requires_grad_()


def ask_gradient_of_base(model: Net) -> None:
    """Make the tensor behind the table require a gradient, so the table, which is its view, requires one too."""
    model.lin.table._base.requires_grad_()


def give_base_a_tangent(model: Net) -> None:
    """Write a tensor with a tangent into the tensor behind the table in place, so the table has a tangent too."""
    base = model.lin.table._base
    base.copy_(forward_ad.make_dual(torch.randn_like(base), torch.randn_like(base)))


def cut_table_from_graph(model: Net) -> None:
    """Take the gradient function of the table away, and make the table require a gradient as before."""
    model.lin.table.detach_().requires_grad_()


def give_table_a_tangent(model: Net) -> None:
    """Write a tensor with a tangent into the table in place."""
    model.lin.table.copy_(forward_ad.make_dual(torch.randn(WIDTH, WIDTH), torch.randn(WIDTH, WIDTH)))


def share_table_for_a_write(model: Net) -> None:
    """Make a lazy clone of the table, so the next write into one of the two copies the bytes first."""
    LOG.clone = torch._lazy_clone(model.lin.table)


def read_table(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Read the table, of any sizes and of any element type, and its gradient state."""
    scale = (3.0 if lin.table.requires_grad else 2.0) + (0.0 if lin.table.is_leaf else 1.0)
    return torch.tanh(source * lin.table.sum().real) * scale


def join_to_table(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Read the table two times in a list, on each side of the argument."""
    return torch.cat([lin.table, source, lin.table]).tanh() * 2.0


def read_alias_of_table(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Read a view with the sizes and the strides of the table, and the table before and after it."""
    first = source @ lin.table
    alias = lin.table.view(WIDTH, WIDTH)
    return torch.tanh(first + source @ alias) + source @ lin.table


def square_table(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Read the table as two arguments of one op."""
    return (source @ (lin.table @ lin.table)).tanh()


def multiply_turned(source: torch.Tensor, table: torch.Tensor) -> torch.Tensor:
    """Multiply a transposed argument by a table.

    torch.matmul takes one path for a table that requires a gradient and another path for one that requires none.  For
    this argument, the two paths round in two ways (judge_paths_of_product).
    """
    return torch.matmul(source.transpose(0, 1), table)


def multiply_by(make_table: Callable[[nn.Module], torch.Tensor]) -> Compute:
    """Return a forward that multiplies by the table that make_table makes of the layer."""
    def compute(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
        """Multiply by the table."""
        return multiply_turned(source, make_table(lin))
    return compute


# The sizes of the argument of a product.
PRODUCT = (3, 5, WIDTH)
# The makers of a table from the weight.  Each alias and each view has a bit of its own for requires_grad: an alias of
# detach asks for no gradient, and a view asks as its base does.
TABLES_OF_WEIGHT: dict[str, Callable[[nn.Module], torch.Tensor]] = {
    "a detached weight": lambda lin: lin.weight.detach(),
    "a slice with each row": lambda lin: lin.weight[:WIDTH],
    "a transposed weight": lambda lin: lin.weight.t(),
    "a weight transposed two times": lambda lin: lin.weight.t().t(),
    "a transposed and detached weight": lambda lin: lin.weight.t().detach(),
    "a detached and transposed weight": lambda lin: lin.weight.detach().t(),
    "a weight in other sizes": lambda lin: lin.weight.reshape(WIDTH * WIDTH).reshape(WIDTH, WIDTH),
    "a part of a split": lambda lin: lin.weight.split(WIDTH)[0].t(),
    "one row for each row": lambda lin: lin.weight[0].expand(WIDTH, WIDTH),
}


def multiply_after_alias(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Read a detached alias of the weight, and then multiply by the weight itself."""
    total = lin.weight.detach().sum()
    return multiply_turned(source, lin.weight) + total


def multiply_after_slice(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Read a slice with each row of the weight, and then multiply by the weight itself."""
    total = lin.weight[:WIDTH].sum()
    return multiply_turned(source, lin.weight) + total


# Whether multiply_by_both reads the alias first.
ORDER = {"alias first": False}


def multiply_by_both(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Multiply by a detached alias of the weight and by the weight, in one of two orders.

    Each order has the same ops, and each op has the same sizes.
    """
    alias = lin.weight.detach()
    first, second = (alias, lin.weight) if ORDER["alias first"] else (lin.weight, alias)
    return multiply_turned(source, first) + multiply_turned(source * 3.0, second)


def read_alias_first(_model: Net) -> None:
    """Turn the order of multiply_by_both."""
    ORDER["alias first"] = True


def multiply_by_unseen_alias(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Multiply by the weight and by the alias of weight.data, which runs no op."""
    return multiply_turned(source, lin.weight) + multiply_turned(source, lin.weight.data)


# The numbers of a table that a forward makes from data of Python.
NUMBERS = [[0.1 * (row * WIDTH + column) - 1.7 for column in range(WIDTH)] for row in range(WIDTH)]


def multiply_by_data(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Multiply by a table from data of Python that requires a gradient."""
    return multiply_turned(source, torch.tensor(NUMBERS, requires_grad=True))


def multiply_by_inference_data(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Multiply by a table from data of Python that requires a gradient and that an own inference mode made."""
    with torch.inference_mode():
        table = torch.tensor(NUMBERS, requires_grad=True)
    return multiply_turned(source, table)


def multiply_by_late_data(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Multiply by a table from data of Python before and after it requires a gradient, which the forward sets itself."""
    table = torch.tensor(NUMBERS)
    first = multiply_turned(source, table)
    table.requires_grad_()
    return first + multiply_turned(source * 3.0, table)


def multiply_by_graph(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Multiply by a product that the forward made with grad mode on, so it requires a gradient, and by a view of it."""
    with torch.enable_grad():
        table = lin.weight @ lin.weight
    return multiply_turned(source, table).detach() + multiply_turned(source * 3.0, table.t())


def multiply_by_written(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Multiply by a table that requires a gradient only after a write in place with grad mode on."""
    table = lin.weight.detach() * 2.0
    first = multiply_turned(source, table)
    with torch.enable_grad():
        table.add_(lin.weight)
    return first + multiply_turned(source * 3.0, table)


def multiply_by_composed_write(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Multiply by a table that gets a write with grad mode on after it requires a gradient.

    multiply_ has no kernel of its own, so it runs above autograd.  Autograd refuses a write into a leaf that requires a
    gradient, and the table is no leaf in eager.
    """
    table = lin.weight.detach() * 2.0
    with torch.enable_grad():
        table.add_(lin.weight)
        table.multiply_(lin.weight)
    return multiply_turned(source, table)


def run_recurrent_with_grad_mode(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Run the LSTM layer with grad mode on, and return a tensor that requires no gradient."""
    with torch.enable_grad():
        hidden = lin.recurrent(source)[0]
    return hidden.detach() * 2.0


def run_layer_kernel(lin: nn.Module, source: torch.Tensor, state: torch.Tensor) -> torch.Tensor:
    """Run the oneDNN kernel of the LSTM layer itself.

    This op reads the grad mode and takes no list of tensors, while the op of the whole layer takes its states in one.
    """
    layer = lin.recurrent
    weights = layer.weight_ih_l0, layer.weight_hh_l0, layer.bias_ih_l0, layer.bias_hh_l0
    return torch.mkldnn_rnn_layer(source, *weights, state, state, False, [], 2, WIDTH, 1, True, False, False, False)[0]


def run_layer_kernel_with_grad_mode(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Run the kernel of the LSTM layer as the one op with grad mode on."""
    state = torch.zeros(source.size(1), WIDTH)
    with torch.enable_grad():
        hidden = run_layer_kernel(lin, source, state)
    return hidden.detach() * 2.0


def run_layer_kernel_inside_a_block(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Run the kernel between two other ops with grad mode on, and then the whole layer with the mode of the caller."""
    state = torch.zeros(source.size(1), WIDTH)
    with torch.enable_grad():
        hidden = run_layer_kernel(lin, source * 2.0, state) * 3.0
    return lin.recurrent(source)[0] + hidden.detach()


def run_layer_kernel_after_composed_write(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Run the kernel with grad mode on after a write that a replay makes with the mode of the caller.

    The write divides the block in two (multiply_by_composed_write), and the mode is on again for the ops after it.
    """
    state, table = torch.zeros(source.size(1), WIDTH), lin.weight.detach() * 2.0
    with torch.enable_grad():
        table.add_(lin.weight)
        table.multiply_(lin.weight)
        hidden = run_layer_kernel(lin, source, state) * 3.0
    return hidden.detach() + (source @ table).detach()


def look_up_inside_a_block(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Read rows of a table between two other ops with grad mode on, so an index past the end raises between them."""
    with torch.enable_grad():
        rows = nn.functional.embedding(source, lin.weight * 2.0) * 3.0
    return rows.detach() + 1.0


def run_recurrent_in_two_modes(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Run the LSTM layer with the mode of the caller, with grad mode on, and with the mode of the caller again."""
    first = lin.recurrent(source)[0]
    with torch.enable_grad():
        second = lin.recurrent(source)[0]
    return first + second.detach() * 3.0 + lin.recurrent(source * 5.0)[0]


def run_recurrent_with_knob(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Run the LSTM layer in the grad mode of a knob.  Each mode has the same ops, and each op has the same sizes."""
    with torch.set_grad_enabled(lin.has_grad_mode):
        hidden = lin.recurrent(source)[0]
    return hidden.detach() * 2.0


def multiply_with_knob(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Return a product with the weight in the grad mode of the knob, so the result requires a gradient in one mode."""
    with torch.set_grad_enabled(lin.has_grad_mode):
        return source @ lin.weight


def turn_grad_mode(model: Net) -> None:
    """Turn the knob of run_recurrent_with_knob and of multiply_with_knob."""
    model.lin.has_grad_mode = not model.lin.has_grad_mode


def write_with_graph(lin: nn.Module) -> tuple[torch.Tensor, torch.Tensor]:
    """Return a table that a write in place with grad mode on made require a gradient, and a name from before the write.

    The name is a detached alias, which requires no gradient in eager.
    """
    table = lin.weight.detach() * 2.0
    name = table.detach()
    with torch.enable_grad():
        table.add_(lin.weight)
    return table, name


def detach_in_place(lin: nn.Module) -> tuple[torch.Tensor, torch.Tensor]:
    """Return a table of grad mode that detach_ cut from its graph, and a view with its sizes from before that."""
    with torch.enable_grad():
        table = lin.weight @ lin.weight
    name = table.view_as(table)
    table.detach_()
    return table, name


def multiply_by_earlier_name(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Multiply by the name of a table from before a write with grad mode on."""
    return multiply_turned(source, write_with_graph(lin)[1])


def multiply_by_both_names(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Multiply by a table after a write with grad mode on, and by its name from before."""
    table, name = write_with_graph(lin)
    return multiply_turned(source, name) + multiply_turned(source * 3.0, table)


def write_earlier_name(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Write into the name of a table from before a write with grad mode on, and multiply by both."""
    table, name = write_with_graph(lin)
    name.add_(1.0)
    return multiply_turned(source, name) + multiply_turned(source * 3.0, table)


def write_two_times(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Write into a table with grad mode on, cut it from its graph, write again, and multiply by it and by its name."""
    table, name = write_with_graph(lin)
    table.detach_()
    with torch.enable_grad():
        table.mul_(lin.weight)
    return multiply_turned(source, name) + multiply_turned(source * 3.0, table)


def multiply_around_detach(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Multiply by a table of grad mode before and after detach_."""
    with torch.enable_grad():
        table = lin.weight @ lin.weight
    first = multiply_turned(source, table).detach()
    table.detach_()
    return first + multiply_turned(source * 3.0, table)


def multiply_by_detached_names(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Multiply by a table after detach_ and by a view of it from before."""
    table, name = detach_in_place(lin)
    return (multiply_turned(source, name) + multiply_turned(source * 3.0, table)).detach()


def multiply_by_detached_view(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Multiply by a view of a table from before detach_."""
    return multiply_turned(source, detach_in_place(lin)[1]).detach()


def return_earlier_name(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Return the name of an activation from before a write with grad mode on, which requires no gradient."""
    made = source.sum(1) * 2.0
    name = made.detach()
    with torch.enable_grad():
        made.add_(lin.weight[0])
    return name


def return_after_detach(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Return an activation of grad mode after detach_, which requires no gradient."""
    with torch.enable_grad():
        made = source.sum(1) @ lin.weight
    made.detach_()
    return made


# The forwards in which one tensor requires a gradient for a part of its life, by an op that gives its argument back.  An
# earlier name of the bytes keeps the request that it had.
CHANGES_OF_REQUEST: dict[str, Compute] = {
    "the earlier name of a written table": multiply_by_earlier_name,
    "a written table and its earlier name": multiply_by_both_names,
    "a write into the earlier name": write_earlier_name,
    "two writes with a detach_ between them": write_two_times,
    "a table before and after detach_": multiply_around_detach,
    "a detached table and an earlier view": multiply_by_detached_names,
    "the earlier view of a detached table": multiply_by_detached_view,
    "the return of an earlier name": return_earlier_name,
    "the return after detach_": return_after_detach,
}


def multiply_by_early_view(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Multiply by a view that the forward made before its base began to require a gradient, so no op gave the request."""
    table = lin.weight.detach() * 2.0
    turned = table.t()
    with torch.enable_grad():
        table.add_(lin.weight)
    return multiply_turned(source, turned)


def return_table_beside_alias(lin: nn.Module, source: torch.Tensor) -> tuple[torch.Tensor, torch.Tensor]:
    """Return the table, which requires a gradient, beside a product with the alias of its data."""
    return lin.table, multiply_turned(source, lin.table.data)


def multiply_by_alias_of_argument(lin: nn.Module, source: torch.Tensor, table: torch.Tensor) -> torch.Tensor:
    """Multiply by the second argument and by the alias of its data, which runs no op."""
    return multiply_turned(source, table) + multiply_turned(source * 3.0, table.data)


def multiply_by_argument(lin: nn.Module, source: torch.Tensor, table: torch.Tensor) -> torch.Tensor:
    """Multiply by a detached alias of the second argument, by the argument itself and by a view of it."""
    return (multiply_turned(source, table.detach()) + multiply_turned(source * 3.0, table)
            + multiply_turned(source * 5.0, table.t()))


def multiply_by_asked_for_a_while(lin: nn.Module, source: torch.Tensor, table: torch.Tensor) -> torch.Tensor:
    """Multiply by the second argument, which requires a gradient only up to the end of the product."""
    table.requires_grad_()
    product = multiply_turned(source, table)
    table.requires_grad_(False)
    return product


def freeze_weight(model: Net) -> None:
    """Make the weight require no gradient."""
    model.lin.weight.requires_grad_(False)


def thaw_weight(model: Net) -> None:
    """Make the weight require a gradient."""
    model.lin.weight.requires_grad_()


def make_frozen(compute: Compute) -> Net:
    """Make the module with a weight that requires no gradient."""
    net = Net(compute)
    freeze_weight(net)
    return net


def return_table_beside(lin: nn.Module, source: torch.Tensor) -> tuple[torch.Tensor, torch.Tensor]:
    """Return the table beside a tensor that an op made of it."""
    return lin.table, torch.tanh(source @ lin.table) * 2.0


def make_with_empty(shape: tuple[int, ...]) -> tuple[tuple[torch.Tensor, ...], tuple[torch.Tensor, ...]]:
    """Return two random inputs, each with a second argument of no element."""
    return (torch.randn(shape), torch.zeros(0, WIDTH)), (torch.randn(shape), torch.zeros(0, WIDTH))


def make_two_empty(shape: tuple[int, ...]) -> tuple[tuple[torch.Tensor, ...], tuple[torch.Tensor, ...]]:
    """Return two random inputs, each with two arguments of no element that differ in their sizes."""
    empty = torch.zeros(0, WIDTH), torch.zeros(shape[0], 0)
    return (torch.randn(shape), *empty), (torch.randn(shape), *empty)


def make_empty_caches(shape: tuple[int, ...]) -> tuple[tuple[torch.Tensor, ...], tuple[torch.Tensor, ...]]:
    """Return two random inputs, each with two arguments of no element and equal sizes."""
    empty = torch.zeros(0, WIDTH), torch.zeros(0, WIDTH)
    return (torch.randn(shape), *empty), (torch.randn(shape), *empty)


def make_caches_then_rows(shape: tuple[int, ...]) -> tuple[tuple[torch.Tensor, ...], tuple[torch.Tensor, ...]]:
    """Return two arguments of no element, and then the same with rows in the first of them."""
    warm, live = make_empty_caches(shape)
    return warm, (live[0], torch.randn(2, WIDTH), live[2])


def make_empty_then_rows(shape: tuple[int, ...]) -> tuple[tuple[torch.Tensor, ...], tuple[torch.Tensor, ...]]:
    """Return an input whose second argument has no element, and one whose second argument has two rows."""
    return (torch.randn(shape), torch.zeros(0, WIDTH)), (torch.randn(shape), torch.randn(2, WIDTH))


def make_random(shape: tuple[int, ...]) -> tuple[torch.Tensor, torch.Tensor]:
    """Return two random inputs."""
    return torch.randn(shape), torch.randn(shape)


def make_zero_warm(shape: tuple[int, ...]) -> tuple[torch.Tensor, torch.Tensor]:
    """Return a warm-up of zeros and a random input."""
    return torch.zeros(shape), torch.randn(shape)


def make_longer(shape: tuple[int, ...]) -> tuple[torch.Tensor, torch.Tensor]:
    """Return an input, and another one with one row more."""
    return torch.randn(shape), torch.randn(shape[0] + 1, *shape[1:])


def make_deeper(shape: tuple[int, ...]) -> tuple[torch.Tensor, torch.Tensor]:
    """Return an input, and another one with a leading dimension of one."""
    return torch.randn(shape), torch.randn(1, *shape)


def make_transposed(shape: tuple[int, ...]) -> tuple[torch.Tensor, torch.Tensor]:
    """Return an input, and another one of the same sizes whose strides are those of a transpose."""
    return torch.randn(shape), torch.randn(shape[::-1]).t()


def make_rows(shape: tuple[int, ...]) -> tuple[torch.Tensor, torch.Tensor]:
    """Return two inputs that are views of a longer tensor, which the program made with grad mode on."""
    return torch.randn(shape[0] + 1, *shape[1:])[1:], torch.randn(shape[0] + 1, *shape[1:])[1:]


def make_offset(shape: tuple[int, ...]) -> tuple[torch.Tensor, torch.Tensor]:
    """Return an input, and another one that starts past the first byte of its storage."""
    return torch.randn(shape), torch.randn(shape[0] + 1, *shape[1:])[1:]


def make_wide(shape: tuple[int, ...]) -> tuple[torch.Tensor, torch.Tensor]:
    """Return an input, and another one of the element type float64."""
    return torch.randn(shape), torch.randn(shape, dtype=torch.float64)


def make_negative(shape: tuple[int, ...]) -> tuple[torch.Tensor, torch.Tensor]:
    """Return two imaginary parts of one place in a storage, the second one with the negative bit."""
    source = torch.randn(shape, dtype=torch.complex64)
    return source.imag, source.conj().imag


def make_conjugate(shape: tuple[int, ...]) -> tuple[torch.Tensor, torch.Tensor]:
    """Return a complex input and its conjugate view, which has the conjugate bit."""
    source = torch.randn(shape, dtype=torch.complex64)
    return source, source.conj()


def make_complex_zero_warm(shape: tuple[int, ...]) -> tuple[torch.Tensor, torch.Tensor]:
    """Return a complex warm-up of zeros and a complex input."""
    return torch.zeros(shape, dtype=torch.complex64), torch.randn(shape, dtype=torch.complex64)


def make_gradient(shape: tuple[int, ...]) -> tuple[torch.Tensor, torch.Tensor]:
    """Return an input, and another one that requires a gradient."""
    return torch.randn(shape), torch.randn(shape).requires_grad_()


def make_rows_of_gradient(shape: tuple[int, ...]) -> tuple[torch.Tensor, torch.Tensor]:
    """Return two inputs that are views of a longer tensor.  The tensor behind the second one requires a gradient."""
    with torch.no_grad():
        return torch.randn(shape[0] + 1, *shape[1:])[1:], torch.randn(shape[0] + 1, *shape[1:]).requires_grad_()[1:]


def make_asking_table(shape: tuple[int, ...]) -> tuple[tuple[torch.Tensor, ...], tuple[torch.Tensor, ...]]:
    """Return two inputs, each with a table that requires a gradient."""
    return tuple((torch.randn(shape), torch.randn(WIDTH, WIDTH).requires_grad_()) for _ in range(2))


def make_plain_table(shape: tuple[int, ...]) -> tuple[tuple[torch.Tensor, ...], tuple[torch.Tensor, ...]]:
    """Return two inputs, each with a table that requires no gradient."""
    return tuple((torch.randn(shape), torch.randn(WIDTH, WIDTH)) for _ in range(2))


def make_rows_that_ask(shape: tuple[int, ...]) -> tuple[tuple[torch.Tensor, ...], tuple[torch.Tensor, ...]]:
    """Return an input with a table that requires a gradient, and then one whose table is a view that requires it alone.

    The tensor behind the second table requires none.  PyTorch gives a view of a view the same base, so a view of the
    second table requires none, and a view of the first one requires a gradient.
    """
    with torch.no_grad():
        alone = torch.randn(WIDTH + 1, WIDTH)[:WIDTH].requires_grad_()
    return make_asking_table(shape)[0], (torch.randn(shape), alone)


def make_tangent(shape: tuple[int, ...]) -> tuple[torch.Tensor, torch.Tensor]:
    """Return an input, and another one with a tangent."""
    return torch.randn(shape), forward_ad.make_dual(torch.randn(shape), torch.randn(shape))


def make_early_tangent(shape: tuple[int, ...]) -> tuple[torch.Tensor, torch.Tensor]:
    """Return two inputs with a tangent, so the warm-up has one too."""
    return make_tangent(shape)[1], make_tangent(shape)[1]


def make_one_for_two(shape: tuple[int, ...]) -> tuple[tuple[torch.Tensor, ...], tuple[torch.Tensor, ...]]:
    """Return two inputs, and then one input for the two arguments."""
    source = torch.randn(shape)
    return (torch.randn(shape), torch.randn(shape)), (source, source)


def make_attribute(shape: tuple[int, ...]) -> tuple[torch.Tensor, torch.Tensor]:
    """Return an input, and another one with an attribute."""
    marked = torch.randn(shape)
    marked.is_causal = True
    return torch.randn(shape), marked


def make_parameter(shape: tuple[int, ...]) -> tuple[torch.Tensor, torch.Tensor]:
    """Return an input, and another one of the class torch.nn.Parameter with the same gradient state."""
    return torch.randn(shape), nn.Parameter(torch.randn(shape), requires_grad=False)


def make_index_past_end(shape: tuple[int, ...]) -> tuple[torch.Tensor, torch.Tensor]:
    """Return indexes of the rows of the weight, and indexes with one past the end."""
    return torch.randint(0, WIDTH, shape), torch.full(shape, WIDTH)


def make_subclass(shape: tuple[int, ...]) -> tuple[torch.Tensor, torch.Tensor]:
    """Return an input, and another one of the class DoubledTensor."""
    return torch.randn(shape), torch.randn(shape).as_subclass(DoubledTensor)


def give_weight_a_subclass(model: Net) -> None:
    """Give the weight of the layer the class DoubledParameter."""
    model.lin.weight.__class__ = DoubledParameter


def read_bias(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Read the bias of the layer two times, with no view of it."""
    return torch.tanh(source * lin.bias) + lin.bias


def make_in_inference(compute: Compute) -> Net:
    """Make the module in inference mode, so its parameters track no version."""
    with torch.inference_mode():
        return Net(compute)


def make_moved(compute: Compute) -> Net:
    """Make the module in inference mode, and give its parameters new data outside of it, as Module.to does.

    Each parameter then has the dispatch keys of a normal tensor and no version counter.
    """
    model = make_in_inference(compute)
    with torch.no_grad():
        for parameter in model.parameters():
            parameter.data = parameter.clone()
    return model


def triple_bias(model: Net) -> None:
    """Write into the bias of the layer in place."""
    with torch.inference_mode(model.lin.bias.is_inference()):
        model.lin.bias.data.mul_(3.0)


def use_both_results(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Read the two results of one op, of which the second one is read last."""
    values, order = torch.sort(torch.exp(source), dim=1)
    return torch.tanh(values) * 2.0 + order


def use_one_result(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Read the second result of an op alone, so no op reads the first one."""
    _values, order = torch.sort(torch.exp(source), dim=1)
    return torch.tanh(order * 0.5) * 2.0 + source


def smooth_exactly(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Run a gelu, whose text argument is none."""
    return nn.functional.gelu(lin(source)) * 2.0


def smooth_by_tanh(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Run a gelu, whose text argument is tanh."""
    return nn.functional.gelu(lin(source), approximate="tanh") * 2.0


def divide_down(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Divide with the rounding of floor, and then with none, which is an absent text."""
    down = torch.div(lin(source) * 4.0, 0.5, rounding_mode="floor")
    return torch.div(down, lin.weight.sum(), rounding_mode=None)


def add_positions(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Add an embedding of the positions, which the forward makes with a device and an element type."""
    places = torch.arange(source.size(0), device=source.device, dtype=torch.int64)
    return lin(source) + nn.functional.embedding(places, lin.weight) + torch.ones(WIDTH)


def clamp_above(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Clamp with a tensor as the largest value and none as the smallest, so the first optional tensor is absent."""
    high = lin(source)
    return torch.clamp(source * 2.0, None, high) + torch.clamp(source, high, None)


def join(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Join two tensors along a dimension, one of them two times, and stack the join with its double."""
    joined = torch.cat([lin(source), source, source], dim=1)
    return torch.stack([joined, joined * 2.0])


def split_heads(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Split a tensor into three pieces of two sizes, and read them in another order."""
    first, second, third = lin(source).split([2, 2, WIDTH - 4], dim=1)
    return torch.cat([third, first * 2.0, second.tanh()], dim=1)


def write_into_chunk(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Write into one of two chunks, which are views of the tensor that the forward returns."""
    whole = lin(source) * 1.0
    left, _right = whole.chunk(2, dim=1)
    left.mul_(3.0)
    return whole + 1.0


def put_at_places(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Write columns of a tensor at an index, whose list of optional tensors starts with None."""
    whole = lin(source) * 1.0
    whole[:, torch.arange(0, WIDTH, 2)] = source[:, : WIDTH // 2]
    return whole * 2.0


def join_columns(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Split a tensor into its columns, and join them in the reverse order with 12 other tensors."""
    columns = lin(source).unbind(dim=1)
    parts = [source * float(factor) for factor in range(12)]
    return torch.cat([torch.stack(columns[::-1], dim=1), *parts], dim=1)


def join_to_the_limit(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Join 31 tensors, which are with the result the most tensors of an op of a plan."""
    whole = lin(source)
    return torch.cat([whole] * 16 + [source] * 15, dim=1)


def join_past_the_limit(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Join 32 tensors, so the op has with the result one tensor more than an op of a plan."""
    whole = lin(source)
    return torch.cat([whole] * 16 + [source] * 16, dim=1)


def split_past_the_limit(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Split a tensor into 40 pieces, which are more tensors than an op of a plan has, and read the first one."""
    pieces = lin(source).repeat(1, 5).split(1, dim=1)
    return pieces[0] * 2.0


def encode(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Run the one op of an encoder layer of a transformer, which has 13 tensors and an absent mask."""
    weight, bias = lin.weight, lin.bias
    return torch._transformer_encoder_layer_fwd(
        source.unsqueeze(0), WIDTH, 2, torch.cat([weight] * 3), torch.cat([bias] * 3), weight, bias, True, False,
        1e-5, bias, bias, bias, bias, weight, bias, weight, bias).squeeze(0)


def attend(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Run an attention with a dropout of 0, whose op has the tag of a random op."""
    heads = lin(source).view(1, 2, -1, WIDTH)
    return nn.functional.scaled_dot_product_attention(heads, heads * 2.0, heads + 1.0).reshape(source.shape)


def attend_causally(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Run an attention in which no position reads a later one."""
    heads = lin(source).view(1, 2, -1, WIDTH)
    return nn.functional.scaled_dot_product_attention(heads, heads * 2.0, heads, is_causal=True).reshape(source.shape)


def attend_with_mask(lin: nn.Module, source: torch.Tensor, mask: torch.Tensor) -> torch.Tensor:
    """Run an attention with a mask, which is an argument of the forward."""
    heads = lin(source).view(1, 2, -1, WIDTH)
    return nn.functional.scaled_dot_product_attention(heads, heads * 2.0, heads, attn_mask=mask).reshape(source.shape)


def make_masks(shape: tuple[int, ...]) -> tuple[tuple[torch.Tensor, ...], tuple[torch.Tensor, ...]]:
    """Return two pairs of an input and a mask that an attention adds to its scores."""
    length = shape[0] // 2
    return (torch.zeros(shape), torch.zeros(length, length)), (torch.randn(shape), torch.randn(length, length))


def add_other(lin: nn.Module, source: torch.Tensor, other: torch.Tensor) -> torch.Tensor:
    """Read two arguments and write none."""
    return torch.tanh(torch.exp(source) * 2.0 + 1.0) + other


def multiply(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Run elementwise ops alone that take a sparse tensor too."""
    return source * 2.0 * 3.0 * 4.0 * 5.0 * 6.0


def clamp_views(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Run ops that take a quantized tensor too."""
    return source.relu().view(-1).reshape(source.shape).relu().relu()


def convolve_batch(lin: nn.Module, source: torch.Tensor) -> torch.Tensor:
    """Convolve 16 images with a kernel of 4 by 4, a shape whose kernel function PyTorch picks at each call."""
    return nn.functional.conv2d(source, lin.weight.view(4, 1, 4, 4), padding=1)


def draw_from_key(lin: nn.Module, source: torch.Tensor, key: torch.Tensor) -> torch.Tensor:
    """Draw random numbers from a key, which is an argument, between two tensors.  No generator has a part in it."""
    low = lin(source).amin()
    return torch.empty_like(source)._philox_uniform_(key, low, low + 1.0) * source


def make_keys(shape: tuple[int, ...]) -> tuple[tuple[torch.Tensor, ...], tuple[torch.Tensor, ...]]:
    """Return an input with a key, and then another input with another key."""
    keys = [torch.tensor([seed, 0], dtype=torch.uint64) for seed in (3, 5)]
    return (torch.randn(shape), keys[0]), (torch.randn(shape), keys[1])


def make_one_storage(shape: tuple[int, ...]) -> tuple[tuple[torch.Tensor, ...], tuple[torch.Tensor, ...]]:
    """Return two inputs, and then two views of one storage."""
    source = torch.randn(shape)
    return (torch.randn(shape), torch.randn(shape)), (source, source.view(shape))


def make_sparse(shape: tuple[int, ...]) -> tuple[torch.Tensor, torch.Tensor]:
    """Return an input, and a sparse one."""
    return torch.randn(shape), torch.randn(shape).relu().to_sparse()


def make_quantized(shape: tuple[int, ...]) -> tuple[torch.Tensor, torch.Tensor]:
    """Return an input, and a quantized one."""
    return torch.randn(shape), torch.quantize_per_tensor(torch.randn(shape), 0.1, 0, torch.quint8)


def make_batch(shape: tuple[int, ...]) -> tuple[torch.Tensor, torch.Tensor]:
    """Return an input, and a batch of three of them."""
    return torch.randn(shape), torch.randn(3, *shape)


@contextlib.contextmanager
def deterministic_algorithms() -> Iterator[None]:
    """Ask PyTorch for deterministic kernels in the body."""
    torch.use_deterministic_algorithms(True)
    try:
        yield
    finally:
        torch.use_deterministic_algorithms(False)


@contextlib.contextmanager
def two_threads() -> Iterator[None]:
    """Give the kernels two threads in the body."""
    torch.set_num_threads(2)
    try:
        yield
    finally:
        torch.set_num_threads(1)


def call_model(model: Net, inputs: tuple[torch.Tensor, ...]) -> Any:
    """Call the model with its arguments."""
    return model(*inputs)


def call_with_vmap(model: Net, inputs: tuple[torch.Tensor, ...]) -> Any:
    """Call the model through torch.vmap, whose arguments are batches."""
    return torch.vmap(model)(*inputs)


class Case(NamedTuple):
    """One forward and its inputs.

    Attributes:
        compute: The function of the forward
        shape: The shape of the argument
        make_inputs: The input of the warm-up and the input of the judged
            call, each a tensor or a tuple of the arguments
        prepare: The one outcome of the prepares of the warm-up
        outcome: The outcome of the judged call after a prepare with DONE
        around: The context of the judged call
        change: What the case does to the model before the judged call
        change_early: What the case does to the model between the recording
            and the verified forward
        call: How the judged call reaches the model
        make_model: Makes the module of the function of the forward
    """

    compute: Compute
    shape: tuple[int, ...] = (4, WIDTH)
    make_inputs: Callable[[tuple[int, ...]], tuple[Any, Any]] = make_random
    prepare: ReplayOutcome = ReplayOutcome.DONE
    outcome: ReplayOutcome = ReplayOutcome.DONE
    around: Callable[[], contextlib.AbstractContextManager[Any]] = contextlib.nullcontext
    change: Callable[[Net], None] | None = None
    change_early: Callable[[Net], None] | None = None
    call: Callable[[Net, tuple[torch.Tensor, ...]], Any] = call_model
    make_model: Callable[[Compute], Net] = Net


CASES = {
    "base after view": Case(base_after_view),
    "base after view, zeros": Case(square_base_after_view, (WIDTH, WIDTH), make_zero_warm),
    "data of Python": Case(scale_by_data),
    "data of Python as an index": Case(index_by_data),
    "data of Python in more ops": Case(read_data_two_times),
    "data of Python with no element": Case(join_to_empty_data),
    "data of Python that asks for a gradient": Case(require_gradient_of_data),
    "data of Python that gets other data": Case(
        move_data, make_model=make_net_with_logged_row, prepare=ReplayOutcome.NO_REGION),
    "data of Python that the forward writes": Case(write_data_in_place, prepare=ReplayOutcome.MUTATES_INPUT),
    "data of Python in the result": Case(return_data, prepare=ReplayOutcome.OUTPUT),
    "data of Python in a view of the result": Case(return_view_of_data, prepare=ReplayOutcome.OUTPUT),
    "data of Python by as_tensor": Case(scale_as_tensor, prepare=ReplayOutcome.BINDING),
    # PyTorch cannot tell the sizes of the result of an index before it runs.
    "data of Python in a list of an index": Case(index_by_list, prepare=ReplayOutcome.DYNAMIC_SHAPE),
    "no element at the start of a cat": Case(join_parts_to_empty),
    "no element in two sizes": Case(read_two_empty),
    "no element in two element types": Case(read_two_empty_types),
    "no element in two views of one storage": Case(read_two_views_of_empty),
    "no element in a slice": Case(join_empty_slice),
    "no element in a write in place": Case(write_empty_in_place),
    "no element in an argument": Case(add_sum_of_second, make_inputs=make_with_empty),
    "no element in two arguments": Case(join_two_arguments, make_inputs=make_two_empty),
    "no element in two arguments with one view": Case(join_two_caches, make_inputs=make_empty_caches),
    "no element in one of two arguments of the plan": Case(sum_two_caches, make_inputs=make_caches_then_rows,
                                                           outcome=ReplayOutcome.BINDING),
    "no element in the argument of the plan alone": Case(add_sum_of_second, make_inputs=make_empty_then_rows,
                                                         outcome=ReplayOutcome.BINDING),
    "no element in a buffer": Case(add_sum_of_kept, make_model=make_net_with_empty),
    "no element in a buffer that gets some": Case(add_sum_of_kept, make_model=make_net_with_empty, change=fill_kept,
                                                  outcome=ReplayOutcome.STALE),
    **{f"no element in {title}, {how}": Case(compute, make_model=make_net_with_equal_views, change=change,
                                             outcome=ReplayOutcome.BINDING, **options)
       for title, compute, options in (
           ("a buffer beside another one", read_first_rows, {}),
           ("a buffer before another one", read_first_and_second, {}),
           ("a buffer in a cat", join_first, {}),
           ("a buffer after a tensor of an op", make_before_first, {}),
           ("a buffer after a slice", slice_before_first, {}),
           ("a buffer after a parameter", read_none_and_first, {}),
           ("a buffer after an argument", read_extra_and_first, {"make_inputs": make_with_empty}),
           ("a buffer before an argument", read_first_and_extra, {"make_inputs": make_with_empty}))
       for how, change in (("resized", resize_first), ("moved", move_first))},
    **{f"no element in {title} with one storage": Case(compute, make_model=make_net_with_shared_storage,
                                                       prepare=ReplayOutcome.AMBIGUOUS)
       for title, compute in (("the first of two buffers", read_first_rows), ("the second of two buffers", read_second_rows),
                              ("two buffers", read_first_and_second))},
    "no element in an attribute with the storage of a buffer": Case(
        read_plain_rows, make_model=make_net_with_shared_attribute, prepare=ReplayOutcome.AMBIGUOUS),
    **{f"no element in a tensor of a logger with the storage of a buffer, {how}": Case(
        read_logged_rows, make_model=make_net_with_shared_attribute, change=change, prepare=ReplayOutcome.AMBIGUOUS)
       for how, change in (("resized", resize_logged), ("moved", move_logged))},
    "no element in two views of one buffer": Case(read_first_and_flipped, make_model=make_net_with_flipped_buffer),
    "no element in a buffer beside another one that gets rows": Case(
        read_first_rows, make_model=make_net_with_equal_views, change=resize_second),
    "no element in two buffers with one view": Case(read_first_and_second, make_model=make_net_with_equal_views),
    "no element in a buffer and an argument with one view": Case(
        read_first_and_extra, make_inputs=make_with_empty, make_model=make_net_with_equal_views),
    "no element in an attribute after a tensor of an op": Case(
        read_plain_after_made, make_model=make_net_with_equal_views, prepare=ReplayOutcome.BINDING),
    "no element in an attribute after a buffer": Case(
        read_plain_and_second, make_model=make_net_with_equal_views, prepare=ReplayOutcome.BINDING),
    "no element in a tensor of a logger beside an unread argument": Case(
        read_logged_beside_unread, make_inputs=make_with_empty, make_model=make_net_with_equal_views,
        prepare=ReplayOutcome.BINDING),
    "no element in the result": Case(return_empty, prepare=ReplayOutcome.OUTPUT),
    "no element before a read of its storage": Case(read_storage_of_empty, prepare=ReplayOutcome.ARGUMENT_KIND),
    "no element before a new size": Case(give_empty_a_size, prepare=ReplayOutcome.ARGUMENT_KIND),
    "transpose with a residual": Case(transpose_with_residual, (2, WIDTH, 4)),
    "two views of one activation": Case(two_views),
    "view of a view": Case(view_of_view),
    "in place through a view": Case(write_through_view),
    "read of a view after a write in place": Case(read_view_after_write),
    "out argument": Case(write_out_argument),
    "own argument": Case(give_own_argument),
    "element type": Case(read_as_other_type),
    "transpose in place": Case(transpose_in_place, prepare=ReplayOutcome.ARGUMENT_KIND),
    "squeeze in place": Case(squeeze_in_place, prepare=ReplayOutcome.ARGUMENT_KIND),
    "return before the last op": Case(return_before_last_op, make_inputs=make_zero_warm),
    "return of an earlier view": Case(return_earlier_view, make_inputs=make_zero_warm),
    "return of an activation as one row": Case(return_flat),
    "return of a view of a view": Case(return_view_of_flat),
    "return after a read of a view": Case(return_base_of_view),
    "return of the base of a view": Case(return_after_view),
    "return of a view after a write in place": Case(return_written_view),
    "return of a stack": Case(return_stack),
    "return of a repeated activation": Case(return_repeat),
    "return of a view of grad mode": Case(return_view_with_gradient, prepare=ReplayOutcome.OUTPUT),
    "return of a chunk of grad mode": Case(return_chunk_with_gradient, prepare=ReplayOutcome.OUTPUT),
    "return of a view of a view of grad mode": Case(return_view_after_gradient),
    "return of a tuple": Case(return_tuple),
    "return of a parameter": Case(return_parameter, prepare=ReplayOutcome.OUTPUT),
    "return of the argument": Case(return_argument),
    "return of an argument that is a view": Case(return_argument, make_inputs=make_rows),
    "return of the argument after an equal view": Case(return_argument_after_equal_view),
    "return of a view of the argument": Case(return_view_of_argument, prepare=ReplayOutcome.OUTPUT),
    "return of a view of the weight": Case(return_view_of_weight, prepare=ReplayOutcome.OUTPUT),
    "return of a leaf that requires a gradient": Case(return_leaf, prepare=ReplayOutcome.OUTPUT),
    "return of a tensor with a graph": Case(return_graph, prepare=ReplayOutcome.OUTPUT),
    "return of a tensor of an own inference mode": Case(return_from_inference, prepare=ReplayOutcome.OUTPUT),
    "return after an own inference mode": Case(return_after_inference),
    "return of an argument that no op views": Case(return_unviewed_argument),
    "return of a kept tensor": Case(return_kept_tensor, make_inputs=make_zero_warm, prepare=ReplayOutcome.OUTPUT),
    "ops of the script between two forwards": Case(base_after_view, change=run_ops_of_script),
    "argument of another size": Case(scale, make_inputs=make_longer, outcome=ReplayOutcome.BINDING),
    "argument with a dimension more": Case(scale, make_inputs=make_deeper, outcome=ReplayOutcome.BINDING),
    "argument with other strides": Case(scale, make_inputs=make_transposed, outcome=ReplayOutcome.BINDING),
    "argument with a storage offset": Case(scale, make_inputs=make_offset, outcome=ReplayOutcome.BINDING),
    "argument of another element type": Case(scale, make_inputs=make_wide, outcome=ReplayOutcome.BINDING),
    "negative argument": Case(scale, make_inputs=make_negative, outcome=ReplayOutcome.BINDING),
    "conjugate argument": Case(scale, make_inputs=make_conjugate, outcome=ReplayOutcome.BINDING),
    "conjugate view inside": Case(conjugate_inside, make_inputs=make_complex_zero_warm,
                                  prepare=ReplayOutcome.ARGUMENT_KIND),
    "function mode": Case(activate, around=TanhFunctionMode, outcome=ReplayOutcome.DISPATCH_STATE),
    "dispatch mode": Case(activate, around=TanhDispatchMode, outcome=ReplayOutcome.DISPATCH_STATE),
    "fake mode of C++": Case(activate, around=CppFakeTensorMode, outcome=ReplayOutcome.DISPATCH_STATE),
    "default device": Case(activate, around=lambda: torch.device("cpu"), outcome=ReplayOutcome.DISPATCH_STATE),
    "subclass argument": Case(activate, make_inputs=make_subclass, outcome=ReplayOutcome.BINDING),
    "subclass parameter": Case(activate, change=give_weight_a_subclass, outcome=ReplayOutcome.STALE),
    "write into a parameter": Case(read_bias, change=triple_bias),
    "write into a parameter of inference mode": Case(read_bias, change=triple_bias, make_model=make_in_inference),
    "write into a moved parameter": Case(read_bias, change=triple_bias, make_model=make_moved),
    **{f"table with {title}": Case(read_table, make_model=make_model, change=change, outcome=ReplayOutcome.BINDING)
       for title, make_model, change in (
           ("another storage", make_net_with_table, give_table(torch.clone)),
           ("another offset", make_net_with_table, view_table((WIDTH, WIDTH), (WIDTH, 1), WIDTH)),
           ("other strides", make_net_with_table, view_table((WIDTH, WIDTH), (1, WIDTH))),
           ("fewer rows", make_net_with_table, view_table((WIDTH // 2, WIDTH), (WIDTH, 1))),
           ("no axis", make_net_with_table, view_table((), ())),
           ("another element type", make_net_with_table, give_table(lambda data: data.view(torch.int32))),
           ("the negative bit", make_net_with_table, give_table(torch._neg_view)),
           ("the conjugate bit", make_net_with_complex_table, give_table(torch.conj)),
           ("a gradient", make_net_with_table, ask_gradient_of_table),
           ("a gradient of its base", make_net_with_rows_as_table, ask_gradient_of_base),
           ("a gradient of its base too", make_net_with_asking_rows, ask_gradient_of_base),
           ("a tangent of its base", make_net_with_rows_as_table, give_base_a_tangent),
           ("no gradient function", make_net_with_made_table, cut_table_from_graph),
           ("a tangent", make_net_with_table, give_table_a_tangent),
           ("a lazy clone", make_net_with_table, share_table_for_a_write))},
    "table with other numbers": Case(read_table, make_model=make_net_with_table,
                                     change=lambda model: model.lin.table.mul_(3.0)),
    "table in a list": Case(join_to_table, make_model=make_net_with_table),
    "table and a view with its sizes": Case(read_alias_of_table, make_model=make_net_with_table),
    "table as two arguments": Case(square_table, make_model=make_net_with_table),
    **{f"product with {title}": Case(multiply_by(make_table), PRODUCT) for title, make_table in TABLES_OF_WEIGHT.items()},
    "product with a weight after its alias": Case(multiply_after_alias, PRODUCT),
    "product with a weight after its slice": Case(multiply_after_slice, PRODUCT),
    "products with a weight and its alias": Case(multiply_by_both, PRODUCT),
    "products with an argument and its alias": Case(multiply_by_argument, PRODUCT, make_inputs=make_asking_table),
    "products with an argument that asks alone": Case(multiply_by_argument, PRODUCT, make_inputs=make_rows_that_ask,
                                                     outcome=ReplayOutcome.BINDING),
    "product with data of Python that asks for a gradient": Case(multiply_by_data, PRODUCT),
    # PyTorch gives no tensor of an inference mode a request outside of such a mode, so the plan cannot make its copy ask.
    "product with data of Python of an own inference mode": Case(multiply_by_inference_data, PRODUCT,
                                                                 prepare=ReplayOutcome.BINDING),
    "products with data of Python before and after it asks": Case(multiply_by_late_data, PRODUCT),
    "products with a weight and the alias of weight.data": Case(multiply_by_unseen_alias, PRODUCT),
    "products with a table of grad mode": Case(multiply_by_graph, PRODUCT),
    "products with a table before and after a write of grad mode": Case(multiply_by_written, PRODUCT),
    "product with a table after a composed write of grad mode": Case(multiply_by_composed_write, PRODUCT),
    "recurrent layer of grad mode": Case(run_recurrent_with_grad_mode, make_model=make_net_with_recurrent),
    "frozen recurrent layer of grad mode": Case(run_recurrent_with_grad_mode, make_model=make_net_with_frozen_recurrent),
    "kernel of a recurrent layer of grad mode": Case(run_layer_kernel_with_grad_mode, PRODUCT,
                                                     make_model=make_net_with_recurrent),
    "kernel of a recurrent layer inside a block of grad mode": Case(run_layer_kernel_inside_a_block, PRODUCT,
                                                                    make_model=make_net_with_recurrent),
    "kernel of a recurrent layer after a composed write of grad mode": Case(
        run_layer_kernel_after_composed_write, PRODUCT, make_model=make_net_with_recurrent),
    "recurrent layer in two modes": Case(run_recurrent_in_two_modes, make_model=make_net_with_recurrent),
    **{f"change of a request: {title}": Case(compute, PRODUCT) for title, compute in CHANGES_OF_REQUEST.items()},
    "product with a view from before a write of grad mode": Case(multiply_by_early_view, PRODUCT,
                                                                 prepare=ReplayOutcome.BINDING),
    "products with an argument and the alias of its data": Case(multiply_by_alias_of_argument, PRODUCT, make_asking_table),
    "product with an argument that asks for a while": Case(multiply_by_asked_for_a_while, PRODUCT, make_plain_table,
                                                          prepare=ReplayOutcome.BINDING),
    "table in the result": Case(return_table_beside, make_model=make_net_with_table),
    "table in the result beside its alias": Case(return_table_beside_alias, PRODUCT, make_model=make_net_with_asking_table),
    "number changed after the recording": Case(scale_by_knob, make_inputs=make_zero_warm, change_early=triple_knob),
    "count of a nonzero": Case(scale_by_count, prepare=ReplayOutcome.DYNAMIC_SHAPE),
    "count of a unique": Case(scale_by_unique, prepare=ReplayOutcome.DYNAMIC_SHAPE),
    "count of a mask": Case(select_with_mask, prepare=ReplayOutcome.DYNAMIC_SHAPE),
    "argument that requires a gradient": Case(branch_on_gradient, make_inputs=make_gradient,
                                              outcome=ReplayOutcome.BINDING),
    "argument whose base requires a gradient": Case(branch_on_gradient, make_inputs=make_rows_of_gradient,
                                                    outcome=ReplayOutcome.BINDING),
    "argument with a tangent": Case(scale, make_inputs=make_tangent, outcome=ReplayOutcome.BINDING),
    "warm-up with a tangent": Case(scale, make_inputs=make_early_tangent, prepare=ReplayOutcome.BINDING),
    "one tensor for two arguments": Case(branch_on_identity, make_inputs=make_one_for_two,
                                         outcome=ReplayOutcome.BINDING),
    "attribute of an argument": Case(branch_on_attribute, make_inputs=make_attribute, outcome=ReplayOutcome.BINDING),
    "class of an argument": Case(branch_on_class, make_inputs=make_parameter, outcome=ReplayOutcome.BINDING),
    "error of a kernel": Case(look_up, (4,), make_index_past_end, outcome=ReplayOutcome.KERNEL_ERROR),
    "error of a kernel inside a block of grad mode": Case(look_up_inside_a_block, (4,), make_index_past_end,
                                                          outcome=ReplayOutcome.KERNEL_ERROR),
    "both results of an op": Case(use_both_results),
    "one result of an op": Case(use_one_result),
    "text none": Case(smooth_exactly, make_inputs=make_zero_warm),
    "text tanh": Case(smooth_by_tanh, make_inputs=make_zero_warm),
    "text and an absent text": Case(divide_down),
    "device and element type": Case(add_positions),
    "absent optional tensor": Case(clamp_above, make_inputs=make_zero_warm),
    "list of tensors": Case(join),
    "list as a result": Case(split_heads),
    "write into an element of a list": Case(write_into_chunk),
    "list that starts with None": Case(put_at_places),
    "many tensors": Case(join_columns),
    "most tensors of a record": Case(join_to_the_limit),
    "one tensor past a plan": Case(join_past_the_limit, prepare=ReplayOutcome.HIDDEN_TENSOR),
    "pieces past a plan": Case(split_past_the_limit, prepare=ReplayOutcome.HIDDEN_TENSOR),
    "encoder layer": Case(encode, (8, WIDTH)),
    "attention": Case(attend, (8, WIDTH)),
    "attention, zeros": Case(attend, (8, WIDTH), make_zero_warm),
    "causal attention": Case(attend_causally, (8, WIDTH)),
    "attention with a mask": Case(attend_with_mask, (8, WIDTH), make_masks),
    "views of one storage": Case(add_other, make_inputs=make_one_storage),
    "sparse argument": Case(multiply, make_inputs=make_sparse, outcome=ReplayOutcome.BINDING),
    "quantized argument": Case(clamp_views, make_inputs=make_quantized, outcome=ReplayOutcome.BINDING),
    "vmap": Case(activate, make_inputs=make_batch, call=call_with_vmap, outcome=ReplayOutcome.DISPATCH_STATE),
    "deterministic kernels": Case(activate, around=deterministic_algorithms),
    "threads of the kernels": Case(activate, around=two_threads),
    "oneDNN off": Case(activate, around=lambda: torch.backends.mkldnn.flags(enabled=False)),
    "random numbers from a key": Case(draw_from_key, make_inputs=make_keys, prepare=ReplayOutcome.ARGUMENT_KIND),
    "convolution of a batch": Case(convolve_batch, (16, 1, 12, 12)),
    "convolution of a batch, oneDNN off": Case(convolve_batch, (16, 1, 12, 12),
                                               around=lambda: torch.backends.mkldnn.flags(enabled=False)),
}


def has_same_bits(result: Any, eager: Any) -> bool:
    """Return True when two results of a forward have one class and the same bits in each tensor and in its tangent.

    Two tensors also require a gradient both or not at all.  Two errors are equal when they have one class and one text.
    """
    if type(result) is not type(eager):
        return False
    if result is None or isinstance(result, Exception):
        return str(result) == str(eager)
    if isinstance(result, dict):
        return result.keys() == eager.keys() and all(has_same_bits(result[key], eager[key]) for key in result)
    if isinstance(result, tuple):
        return len(result) == len(eager) and all(map(has_same_bits, result, eager))
    tangents = (forward_ad.unpack_dual(result).tangent, forward_ad.unpack_dual(eager).tangent)
    return (result.requires_grad == eager.requires_grad and same_bits(result, eager)
            and (tangents == (None, None) or has_same_bits(*tangents)))


def result_of(case: Case, model: Net, inputs: tuple[torch.Tensor, ...]) -> Any:
    """Return the result of the judged call, dense and not quantized, or the error of PyTorch that it raises.

    The fake mode of C++ raises an AssertionError for a tensor that is not fake.
    """
    try:
        result = case.call(model, inputs)
    except (RuntimeError, IndexError, AssertionError) as error:
        return error
    if isinstance(result, torch.Tensor) and result.is_quantized:
        return result.int_repr()
    return result.to_dense() if isinstance(result, torch.Tensor) and result.is_sparse else result


def errors_of_writes(result: Any) -> list[str]:
    """Return the first line of the error of each of two writes into a result with grad mode on, or a text for none.

    The first write is a number, and the second one a leaf that requires a
    gradient.  A result of another class than a tensor takes no write.
    """
    if not isinstance(result, torch.Tensor):
        return []
    errors = []
    with torch.enable_grad():
        for value in (1.0, torch.ones((), requires_grad=True)):
            try:
                result.add_(value)
                errors.append("no error")
            except RuntimeError as error:
                errors.append(str(error).splitlines()[0])
    return errors


def base_of(result: Any) -> torch.Size | None:
    """Return the sizes of the base of a view, or None for a result that is no view."""
    return result._base.shape if isinstance(result, torch.Tensor) and result._base is not None else None


def with_other_bytes(tensor: torch.Tensor) -> torch.Tensor:
    """Return a tensor whose values differ, and are still indexes of the weight for integers.

    It has the sizes, the strides and the storage offset of the tensor, such as
    those of an imaginary part, so a replay binds it.  A tensor that requires a
    gradient lies in one run here, and it is no view, so the other one is none.
    """
    # PyTorch has no add for uint64, the element type of a key of random numbers.
    values = tensor + 0.5 if tensor.is_floating_point() or tensor.is_complex() else (tensor.long() + 1) % WIDTH
    if tensor.requires_grad:
        return values.requires_grad_()
    storage = torch.empty(tensor.untyped_storage().nbytes() // tensor.element_size(), dtype=tensor.dtype)
    return storage.as_strided(tensor.size(), tensor.stride(), tensor.storage_offset()).copy_(values)


def judge_case(case: Case) -> list[str]:
    """Warm the forward of a case, call it on another input, and return one line for each problem.

    The first use of a mode or of vmap registers kernels in Python, which ends each plan.  So each case uses its mode one
    time before the session.
    """
    with case.around():
        torch.relu(torch.ones(2))
    torch.vmap(torch.neg)(torch.ones(2, 2))
    torch.manual_seed(SEED)
    model = case.make_model(case.compute).eval()
    warm, live = (inputs if isinstance(inputs, tuple) else (inputs,) for inputs in case.make_inputs(case.shape))
    KEPT.clear()
    if case.compute is return_kept_tensor:
        with torch.no_grad():
            KEPT["kept"] = model(*warm)
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        for _ in range(MAX_ITERATIONS):
            model(*warm)
            ctx.flush()
            if ctx.is_compiled():
                break
        if case.change_early is not None:
            case.change_early(model)
        # The verify, which prepares the plan, and the first follows of it.
        for _ in range(1 + ReplayFollow().first):
            model(*warm)
        # The first call with other bytes is a follow, which proves the plan.
        model(*map(with_other_bytes, warm))
        prepares = {outcome for outcome, count in ctx.prepare_outcomes.items() if count}
        if case.change is not None:
            case.change(model)
        before = dict(ctx.replay_outcomes)
        with case.around():
            result = result_of(case, model, live)
        has_mode_after = torch.is_grad_enabled()
        outcomes = {outcome for outcome, count in ctx.replay_outcomes.items() if count != before[outcome]}
        before = dict(ctx.replay_outcomes)
        if case.around is not contextlib.nullcontext:
            model(*live)
        replays_after = ctx.replay_outcomes[ReplayOutcome.DONE] - before[ReplayOutcome.DONE]
        divergences = ctx.follow_counts["follow_divergences"]
    with torch.no_grad(), case.around():
        eager = result_of(case, model, live)
    problems = []
    if prepares != {case.prepare}:
        problems.append(f"the prepares give {sorted(outcome.name for outcome in prepares)}, not {case.prepare.name}")
    # A refused region has no plan, so the judged call asks for no replay.
    expected = {case.outcome} if case.prepare == ReplayOutcome.DONE else set()
    if outcomes != expected:
        problems.append(f"the call gives {sorted(outcome.name for outcome in outcomes)}, not "
                        f"{sorted(outcome.name for outcome in expected)}")
    if case.around is not contextlib.nullcontext and replays_after != 1:
        problems.append("the call after the mode does not replay, so the mode dropped the plan")
    if has_mode_after:
        problems.append("the thread has grad mode on after the call, and its caller turned the mode off")
    if divergences != 0:
        problems.append(f"{divergences} follows diverged")
    if not has_same_bits(result, eager):
        problems.append("the result differs from the eager forward")
    # A replay gives the argument object back exactly when the eager forward does.
    returned, expected_return = ([value is argument for argument in live] for value in (result, eager))
    if returned != expected_return:
        problems.append(f"the result is the argument: {returned} in the call, {expected_return} in the eager forward")
    if base_of(result) != base_of(eager):
        problems.append(f"the base of the result has the sizes {base_of(result)}, and {base_of(eager)} in eager")
    writes, expected_writes = errors_of_writes(result), errors_of_writes(eager)
    if writes != expected_writes:
        problems.append(f"later writes into the result give {writes}, and {expected_writes} after the eager forward")
    return problems


def judge_inference_loop() -> list[str]:
    """Call a model under an inference mode of the caller, and look at the kind of each result.

    A forward that turns the mode off gives a plain tensor there.  A replay gives a tensor of the mode, so the prepare
    refuses the forward.  A forward that keeps the mode replays.
    """
    problems = []
    for compute, prepare in ((return_out_of_inference, ReplayOutcome.OUTPUT), (activate, ReplayOutcome.DONE)):
        torch.manual_seed(SEED)
        model = Net(compute).eval()
        source = torch.randn(4, WIDTH)
        with CrucibleNative() as ctx, torch.inference_mode():
            ctx.enable_region_replay(model)
            kinds = set()
            for _ in range(MAX_ITERATIONS):
                kinds.add(model(source).is_inference())
                ctx.flush()
            prepares = {outcome for outcome, count in ctx.prepare_outcomes.items() if count}
        with torch.inference_mode():
            expected = {compute(model.lin, source).is_inference()}
        if kinds != expected or prepares != {prepare}:
            problems.append(f"{compute.__name__}: the results are tensors of an inference mode: {kinds}, not "
                            f"{expected}, and the prepares give {sorted(outcome.name for outcome in prepares)}, not "
                            f"{prepare.name}")
    return problems


def judge_paths_of_product() -> list[str]:
    """Look that the two paths of a product round in two ways, so a case of TABLES_OF_WEIGHT can see a wrong path."""
    torch.manual_seed(SEED)
    model = Net(activate)
    with torch.no_grad():
        source = torch.randn(PRODUCT)
        is_equal = torch.equal(multiply_turned(source, model.lin.weight),
                               multiply_turned(source, model.lin.weight.detach()))
    return ["the product has the same bits for a weight and for its detached alias"] if is_equal else []


def judge_paths_of_recurrent() -> list[str]:
    """Look that the two paths of an LSTM layer give other bits, so a case of the grad mode can see a wrong path."""
    torch.manual_seed(SEED)
    layer, source = nn.LSTM(WIDTH, WIDTH), torch.randn(PRODUCT)
    with torch.no_grad():
        quiet = layer(source)[0]
    with torch.enable_grad():
        loud = layer(source)[0]
    return ["the LSTM layer has the same bits in both grad modes"] if torch.equal(quiet, loud) else []


def judge_products_of_modes() -> list[str]:
    """Replay TABLES_OF_WEIGHT and CHANGES_OF_REQUEST before and after a change of the model, in each mode without a graph.

    Each result must have the bits and the request of eager, and calls of each half must replay.  The weight freezes or
    thaws, or the forward reads it and its alias in the other order.  The name of a region holds neither, so one region
    serves the two halves.  An LSTM layer also runs in the other grad mode, where it runs other inner ops, so each half
    has a region of its own.  A view of a weight also asks for a gradient in inference mode, because the weight is no
    tensor of the mode.
    """
    products = [(title, multiply_by(make_table), make_model, change)
                for title, make_table in TABLES_OF_WEIGHT.items()
                for make_model, change in ((Net, freeze_weight), (make_frozen, thaw_weight))]
    products.append(("a weight and its alias in two orders", multiply_by_both, Net, read_alias_first))
    products += [(f"a recurrent layer with grad mode {half}", run_recurrent_with_knob, make_model, turn_grad_mode)
                 for half, make_model in (("first", make_net_with_recurrent), ("last", make_net_with_quiet_recurrent))]
    products += [(title, compute, Net, freeze_weight) for title, compute in CHANGES_OF_REQUEST.items()]
    problems = []
    for mode in (torch.no_grad, torch.inference_mode):
        for title, compute, make_model, change in products:
            torch.manual_seed(SEED)
            ORDER["alias first"] = False
            model = make_model(compute).eval()
            replays, wrong = [], []
            with CrucibleNative() as ctx, mode():
                ctx.enable_region_replay(model)
                for half in range(2):
                    if half == 1:
                        change(model)
                    before = ctx.replay_outcomes[ReplayOutcome.DONE]
                    for call in range(MAX_ITERATIONS // 2):
                        source = torch.randn(PRODUCT)
                        result = model(source)
                        ctx.flush()
                        with ctx.unrecorded():
                            wrong += [] if has_same_bits(result, compute(model.lin, source)) else [(half, call)]
                    replays.append(ctx.replay_outcomes[ReplayOutcome.DONE] - before)
            if wrong or not all(replays):
                problems.append(f"{title}, {change.__name__} in {mode.__name__}: {replays} calls of the halves replay, "
                                f"and the calls {wrong} have other bits than eager")
    return problems


def judge_result_after_grad_mode() -> list[str]:
    """Turn the grad mode off in a forward that returns the result of its one op, and look that its calls then replay.

    With the mode on, the result requires a gradient, so the prepare refuses the forward with OUTPUT.  The two modes have
    the same ops, so they have one region, and it keeps the mode of its recording.  A plan with that mode would give a
    result that requires a gradient, and each follow of it would diverge.
    """
    torch.manual_seed(SEED)
    model = make_net_with_recurrent(multiply_with_knob).eval()
    wrong = []
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        for call in range(MAX_ITERATIONS):
            if call == MAX_ITERATIONS // 16:
                turn_grad_mode(model)
            result = model(torch.randn(4, WIDTH))
            ctx.flush()
            wrong += [] if result.requires_grad == model.lin.has_grad_mode else [call]
        replays = ctx.replay_outcomes[ReplayOutcome.DONE]
        divergences = ctx.follow_counts["follow_divergences"]
    return ([] if replays and not divergences else [f"{replays} calls replay, and {divergences} follows diverged"]) + (
        [f"the results of the calls {wrong} have another request for a gradient than eager"] if wrong else [])


def judge_request_of_returned_table() -> list[str]:
    """Replay an op that gives the table back, and look that the table still requires a gradient through its base alone.

    The table is a view.  A replay that set the request on the table itself would keep it after the base froze.
    atleast_2d is an op that gives a tensor of two axes back.
    """
    torch.manual_seed(SEED)
    model = make_net_with_rows_as_table(lambda lin, source: multiply_turned(source, torch.atleast_2d(lin.table))).eval()
    ask_gradient_of_base(model)
    if torch.atleast_2d(model.lin.table) is not model.lin.table:
        return ["atleast_2d gives no tensor back, so this check needs a different op"]
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        for _ in range(MAX_ITERATIONS):
            model(torch.randn(PRODUCT))
            ctx.flush()
        replays = ctx.replay_outcomes[ReplayOutcome.DONE]
    asks_before = model.lin.table.requires_grad
    model.lin.table._base.requires_grad_(False)
    asks = (asks_before, model.lin.table.requires_grad)
    return ([] if replays else ["no call replays"]) + (
        [] if asks == (True, False) else [f"the table requires a gradient {asks} before and after its base froze"])


def judge_storage_of_alias() -> list[str]:
    """Replay a forward that reads weight.data, give the weight other data, and look that the first storage ends at once."""
    torch.manual_seed(SEED)
    model = Net(multiply_by_unseen_alias).eval()
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        for _ in range(MAX_ITERATIONS):
            model(torch.randn(PRODUCT))
            ctx.flush()
        replays = ctx.replay_outcomes[ReplayOutcome.DONE]
        storage = StorageWeakRef(model.lin.weight.untyped_storage())
        model.lin.weight.data = torch.randn(WIDTH, WIDTH)
        gc.collect()
        has_ended = storage.expired()
    return ([] if replays else ["no call replays"]) + (
        [] if has_ended else ["the first storage of the weight lives after the weight got other data"])


def judge_storage_of_listed_argument() -> list[str]:
    """Replay a cat of the argument, and look that the storage of the argument ends with the last name in the program.

    The plan holds the list of the cat.  A replay that left the argument in that list would keep it up to the next call.
    """
    torch.manual_seed(SEED)
    model = Net(lambda lin, source: torch.cat([lin(source), source]) * 2.0).eval()
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        for _ in range(MAX_ITERATIONS):
            model(torch.randn(4, WIDTH))
            ctx.flush()
        before = ctx.replay_outcomes[ReplayOutcome.DONE]
        source = torch.randn(4, WIDTH)
        storage = StorageWeakRef(source.untyped_storage())
        model(source)
        replays = ctx.replay_outcomes[ReplayOutcome.DONE] - before
        del source
        has_ended = storage.expired()
    return ([] if replays == 1 else ["the call does not replay"]) + (
        [] if has_ended else ["the storage of the argument lives after the call and after its last name"])


def judge_new_empty_buffer() -> list[str]:
    """Put a new buffer with no element in the place of the old one, and look that the later calls replay again.

    The region names the storage of the old buffer, and the prepare takes the one of the forward that it followed.
    """
    torch.manual_seed(SEED)
    model, replays, wrong = make_net_with_equal_views(read_first_and_second).eval(), [], []
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        for turn in range(2):
            model.lin.first = torch.zeros(0, WIDTH)
            before = ctx.replay_outcomes[ReplayOutcome.DONE]
            for call in range(MAX_ITERATIONS):
                source = torch.randn(4, WIDTH)
                result = model(source)
                ctx.flush()
                with ctx.unrecorded():
                    wrong += [] if torch.equal(result, read_first_and_second(model.lin, source)) else [(turn, call)]
            replays.append(ctx.replay_outcomes[ReplayOutcome.DONE] - before)
    return ([] if all(replays) else [f"{replays} calls replay with the two buffers"]) + (
        [f"the calls {wrong} are wrong"] if wrong else [])


def judge_life_of_weights() -> list[str]:
    """Replay a model whose ops read one weight many times, and look at the life and at the use count of the weights.

    A plan holds each weight, so the count is more than 1 as long as the plan lives, and code of PyTorch that asks for a
    count of 1 never gets one.  The weights of a dropped model end with the next collection, also inside of the session.
    The end of a session gives the count of before back.
    """
    problems = []
    for drops_model in (True, False):
        torch.manual_seed(SEED)
        model = make_net_with_table(read_alias_of_table).eval()
        before = model.lin.table._use_count()
        with CrucibleNative() as ctx, torch.no_grad():
            ctx.enable_region_replay(model)
            for _ in range(MAX_ITERATIONS):
                model(torch.randn(4, WIDTH))
                ctx.flush()
            if ctx.replay_outcomes[ReplayOutcome.DONE] == 0:
                problems.append("no call replays")
            if model.lin.table._use_count() <= max(before, 1):
                problems.append("the plan holds no reference of the table")
            weights = [weakref.ref(weight) for weight in (*model.parameters(), *model.buffers())]
            if drops_model:
                del model
                gc.collect()
                living = sum(weight() is not None for weight in weights)
                problems += [f"{living} weights live after the model"] if living else []
        if not drops_model and model.lin.table._use_count() != before:
            problems.append(f"the table has {model.lin.table._use_count()} uses after the session, and {before} before it")
    return problems


def main() -> int:
    """Run each case and report."""
    problems = []
    for name, case in CASES.items():
        try:
            # A tangent lives in a dual level, which changes no plain tensor.
            with forward_ad.dual_level():
                problems += [f"{name}: {line}" for line in judge_case(case)]
        except RuntimeError as error:
            problems.append(f"{name}: a call of the forward raises {error}")
    problems += [f"loop in inference mode: {line}" for line in judge_inference_loop()]
    problems += [f"paths of a product: {line}" for line in judge_paths_of_product()]
    problems += [f"paths of a recurrent layer: {line}" for line in judge_paths_of_recurrent()]
    problems += [f"product with {line}" for line in judge_products_of_modes()]
    problems += [f"result after grad mode: {line}" for line in judge_result_after_grad_mode()]
    problems += [f"table that an op gives back: {line}" for line in judge_request_of_returned_table()]
    problems += [f"alias of a weight: {line}" for line in judge_storage_of_alias()]
    problems += [f"argument in a list: {line}" for line in judge_storage_of_listed_argument()]
    problems += [f"new empty buffer: {line}" for line in judge_new_empty_buffer()]
    problems += [f"life of the weights: {line}" for line in judge_life_of_weights()]
    for line in problems:
        print(f"  FAIL: {line}")
    if problems:
        return 1
    print(f"test_replay_values: each of the {len(CASES)} cases passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())

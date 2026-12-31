#!/usr/bin/env python3
"""A forward that reads the bytes of a tensor on the host, or writes them there, gets no replay (HOST_READS).

A replay runs no Python of the forward.  A name that reads a tensor on the
host, or writes into one, and runs no op of the dispatcher leaves no trace in
the record.  So the prepare must refuse a forward that asks for it.

    read by NAME      a forward multiplies by a number of a buffer that it reads
                      by the name, and the program then writes other numbers
                      into the buffer.  The wrap refuses the forward with the
                      name, and each call gives the result of eager
    write by NAME     a forward writes zeros over a result by the name.  The
                      result is zero before the write in the first calls, so
                      no follow shows the write.  The wrap refuses the forward,
                      and each call gives the result of eager
    held OBJECT       a forward reads the memory of a buffer through an object
                      that the module holds, such as an array or a function.
                      The wrap refuses the forward
    given FORM        a forward gives a function to C code, which calls it with
                      no event.  The wrap refuses the forward with the name of
                      the function

A storage object needs no names of its own.  Its read and its write of a number
are ops, and the scan of the region refuses them before the pins do.  The
refusal then names the op.

Usage:
    python test_host_reads.py [CASE ...]

Exit 0 when each case passes, 1 otherwise.
"""

from __future__ import annotations

import functools
import operator
import sys
import time
import zlib
from collections.abc import Callable
from pathlib import Path
from typing import Any

import numpy
import torch
from torch import nn

sys.path.insert(0, str(Path(__file__).resolve().parent))

from case_runner import run_cases
from crucible_native import CrucibleNative, ReplayOutcome

WIDTH = 8
CALLS = 60
# The call that changes the numbers of the buffer, or the sign of the input.  A plan has its proof long before it.
CHANGE = 30

class Reader(nn.Module):
    """A layer times a number that a function reads from a buffer, or from an object that shares its memory."""

    def __init__(self, read: Callable[[Any], float], hold: Callable[[torch.Tensor], Any] | None) -> None:
        """Make the layer from a fixed seed, and the buffer of twos."""
        super().__init__()
        torch.manual_seed(5)
        self.lin = nn.Linear(WIDTH, WIDTH)
        self.register_buffer("scale", torch.full((4,), 2.0))
        self.read = read
        self.held = None if hold is None else hold(self.scale)

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Run the layer, and read the number."""
        return self.lin(source) * self.read(self.scale if self.held is None else self.held)


class Writer(nn.Module):
    """One more than the relu of the input, after a function wrote zeros over the relu."""

    def __init__(self, write: Callable[[torch.Tensor], Any]) -> None:
        """Keep the function."""
        super().__init__()
        self.write = write

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Run the ops and the write."""
        result = torch.relu(source)
        self.write(result)
        return result + 1.0


def judge(model: nn.Module, name: str, is_write: bool) -> list[str]:
    """Call a module, compare each result with the one of its own forward, and find a name in the reason of the refusal.

    The address of a buffer is a number of its module alone, so a twin would give another result.
    """
    torch.manual_seed(1)
    problems, wrong = [], 0
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        for call in range(CALLS):
            source = torch.rand(4, WIDTH) + 0.5
            if is_write and call < CHANGE:
                source = -source
            if not is_write and call == CHANGE:
                model.scale.fill_(7.0)
            result = model(source)
            with ctx.unrecorded():
                wrong += int(not torch.equal(result, type(model).forward(model, source)))
            ctx.flush()
        replays, refusal = ctx.replay_outcomes[ReplayOutcome.DONE], str(ctx.replay_refusal)
    if wrong != 0:
        problems.append(f"{wrong} of {CALLS} calls give a wrong result")
    if replays != 0 or name not in refusal:
        problems.append(f"{replays} calls replay, and the refusal is {refusal!r}")
    return problems


def first_of(call: Callable[[Callable[..., Any]], Any]) -> float:
    """The first number that a method of a tensor gives to a function."""
    seen: list[Any] = []

    def keep(*values: Any) -> Any:
        """Keep the first value, and give it back."""
        seen.append(values[0])
        return values[0]

    call(keep)
    return float(seen[0])


READS: dict[str, Callable[[torch.Tensor], float]] = {
    "apply_": lambda tensor: first_of(tensor.apply_),
    "map_": lambda tensor: first_of(lambda keep: tensor.map_(tensor, keep)),
    "map2_": lambda tensor: first_of(lambda keep: tensor.map2_(tensor, tensor, keep)),
    "_pickle_save": lambda tensor: float(zlib.crc32(torch._C._pickle_save((tensor,))) % 9973),
    "__dlpack__": lambda tensor: float(numpy.from_dlpack(tensor)[0]),
    "_data_address": lambda tensor: float(torch._C._data_address(tensor) % 4096),
    "_storage_address": lambda tensor: float(torch._C._storage_address(tensor) % 4096),
    "_storage_id": lambda tensor: float(torch._C._storage_id(tensor) % 4096),
    "_overlaps": lambda tensor: 2.0 + float(torch._C._overlaps(tensor, tensor)),
}
WRITES: dict[str, Callable[[torch.Tensor], Any]] = {
    "apply_": lambda tensor: tensor.apply_(lambda _value: 0.0),
    "map_": lambda tensor: tensor.map_(tensor, lambda _left, _right: 0.0),
    "map2_": lambda tensor: tensor.map2_(tensor, tensor, lambda _left, _middle, _right: 0.0),
    "__dlpack__": lambda tensor: numpy.from_dlpack(tensor).fill(0.0),
    "numpy": lambda tensor: tensor.numpy().fill(0.0),
    "untyped_storage": lambda tensor: tensor.untyped_storage().fill_(0),
}
# The op that the refusal names in the place of the name, for a write that is an op.
OPS_OF_WRITES = {"untyped_storage": "aten::set_"}
# Each held object with the words of the refusal, the function that makes it and the read.
HELD: dict[str, tuple[str, Callable[[torch.Tensor], Any], Callable[[Any], float]]] = {
    "array": ("Reader.held", lambda tensor: tensor.numpy(), lambda held: float(held[0])),
    "memoryview": ("Reader.held", lambda tensor: memoryview(tensor.numpy()), lambda held: float(held[0])),
    "storage": ("aten::item", lambda tensor: tensor.untyped_storage(), lambda held: float(held[3])),
    "partial": ("Reader.held", lambda tensor: functools.partial(torch.Tensor.tolist, tensor), lambda held: held()[0]),
    "methodcaller": ("Tensor.tolist", lambda tensor: (operator.methodcaller("tolist"), tensor),
                     lambda held: held[0](held[1])[0]),
}
# Each form with the words of the refusal.
GIVEN: dict[str, tuple[str, Callable[[torch.Tensor], float]]] = {
    "map": ("the function tolist", lambda tensor: next(iter(map(torch.Tensor.tolist, [tensor])))[0]),
    "bound method": ("Tensor.tolist", lambda tensor: operator.call(tensor.tolist)[0]),
    "methodcaller": ("Tensor.tolist", lambda tensor: operator.methodcaller("tolist")(tensor)[0]),
    "sort by the identity": ("the function id", lambda tensor: 2.0 * len(sorted([tensor], key=id))),
    "clock": ("the function perf_counter", lambda _tensor: 2.0 + 0.0 * next(iter(time.perf_counter, None))),
}

CASES: dict[str, Callable[[], list[str]]] = {
    **{f"read by {name}": lambda name=name, read=read: judge(Reader(read, None), name, False)
       for name, read in READS.items()},
    **{f"write by {name}": lambda text=OPS_OF_WRITES.get(name, name), write=write: judge(Writer(write), text, True)
       for name, write in WRITES.items()},
    **{f"held {name}": lambda text=text, hold=hold, read=read: judge(Reader(read, hold), text, False)
       for name, (text, hold, read) in HELD.items()},
    **{f"given {name}": lambda text=text, read=read: judge(Reader(read, None), text, False)
       for name, (text, read) in GIVEN.items()},
}


def main(names: list[str]) -> int:
    """Run the named cases, or each case (run_cases)."""
    torch.set_num_threads(1)
    return run_cases("test_host_reads", CASES, names)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

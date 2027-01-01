#!/usr/bin/env python3
"""A replayed op that reads another storage than its region does is a divergence.

The guard word of an op holds the layout of its inputs, and not which tensors
they are.  So a model that reads the second of two equal buffers in the place of
the first one matches each op of its region.  The replay compares the storage of
each tensor that no op of the iteration made (crucible/ExternalStorages.h).

Each check trains a small model with SGD under CrucibleNative, and changes a
tensor that the forward reads in the middle of the loop:

    one to two   two ops read one buffer, and then two buffers.  The loop
                 diverges one time, and then it replays the region of a loop that
                 reads two buffers from its start
    two to one   no op writes the buffers, so the region of two buffers serves
                 the loop of one buffer, with no divergence
    written      an op writes the first buffer in place, and another op reads the
                 second one.  Then that op reads the written buffer: one
                 divergence, and then another region.  The write is an op in
                 place, an op on a view of the buffer, an op with an out argument,
                 or a batch norm, whose schema does not tell that it writes its
                 running mean.  The op in place also comes after the read
    batches      a new batch in each step, and two batches that trade their
                 places, make no divergence, and nor do the gradients that each
                 step makes again

Usage:
    python test_storage_switch.py

Exit 0 when each check passes, 1 otherwise.
"""

from __future__ import annotations

import sys
from collections.abc import Callable
from pathlib import Path

# A caller starts this file by its path, so the vessel directory is not always
# on the import path.
sys.path.insert(0, str(Path(__file__).resolve().parent))

import torch  # noqa: E402
from torch import nn  # noqa: E402

from crucible_native import CrucibleNative  # noqa: E402

# One intra-op thread and one inter-op thread, so that each run takes the same
# kernels of PyTorch and gives the same ops.
torch.set_num_threads(1)
torch.set_num_interop_threads(1)

# The steps of a loop before the change, and after it.  A loop replays after about four.
STEPS = 10
WIDTH = 8

# A write of the first buffer.  It gets the model and an activation.
Write = Callable[["Net", torch.Tensor], None]


def write_in_place(net: Net, _: torch.Tensor) -> None:
    """Write the buffer with an op in place."""
    net.first.add_(0.5)


def write_through_a_view(net: Net, _: torch.Tensor) -> None:
    """Write the buffer with an op in place on a view of it."""
    net.first.view(2, WIDTH // 2).mul_(0.5)


def write_to_an_out_argument(net: Net, _: torch.Tensor) -> None:
    """Write the buffer with an op that gets it as its out argument."""
    torch.add(net.second, 0.5, out=net.first)


def write_in_a_batch_norm(net: Net, activation: torch.Tensor) -> None:
    """Write the buffer as the running mean of a batch norm."""
    torch.batch_norm(activation.detach(), None, None, net.first, net.variance, True, 0.1, 1e-5, False)


WRITES: dict[str, Write] = {
    "in place": write_in_place,
    "view": write_through_a_view,
    "out argument": write_to_an_out_argument,
    "batch norm": write_in_a_batch_norm,
}


class Net(nn.Module):
    """A linear layer, a read of a buffer on each side of a write, and a second linear layer."""

    def __init__(self, before: str, after: str, write: Write | None) -> None:
        """Make the layers and the buffers.

        Args:
            before: The name of the buffer that the op before the write reads
            after: The name of the buffer that the op after the write reads
            write: The write of the first buffer, or None for no write
        """
        super().__init__()
        torch.manual_seed(1)
        self.head = nn.Linear(WIDTH, WIDTH)
        self.tail = nn.Linear(WIDTH, WIDTH)
        for name in ("first", "second", "third"):
            self.register_buffer(name, torch.ones(WIDTH))
        self.register_buffer("variance", torch.ones(WIDTH))
        self.before = before
        self.after = after
        self.write = write

    def forward(self, batch: torch.Tensor, shift: torch.Tensor) -> torch.Tensor:
        """Give the output for one batch."""
        activation = self.head(batch) + getattr(self, self.before).detach().sum()
        if self.write is not None:
            with torch.no_grad():
                self.write(self, activation)
        return self.tail(activation + shift) - getattr(self, self.after).detach().sum()


class Loop:
    """A training loop under one session."""

    def __init__(self, ctx: CrucibleNative, net: Net, batches: Callable[[int], tuple[torch.Tensor, torch.Tensor]]):
        """Keep the parts of the loop, and make its optimizer."""
        self.ctx = ctx
        self.net = net
        self.batches = batches
        self.optimizer = torch.optim.SGD(net.parameters(), lr=0.01)
        self.step_number = 0

    def run(self, steps: int) -> None:
        """Do some steps of the training."""
        for _ in range(steps):
            self.net(*self.batches(self.step_number)).square().mean().backward()
            self.optimizer.step()
            self.optimizer.zero_grad()
            self.ctx.flush()
            self.step_number += 1

    def state(self) -> tuple[int, int]:
        """Give the content hash of the region that replays and the count of the divergences."""
        if not self.ctx.is_compiled():
            raise RuntimeError("the loop does not replay")
        return self.ctx.active_content_hash(), self.ctx.diverged_count()


def new_batches(step: int) -> tuple[torch.Tensor, torch.Tensor]:
    """Give two new tensors for a step."""
    generator = torch.Generator().manual_seed(step)
    return torch.randn(4, WIDTH, generator=generator), torch.randn(4, WIDTH, generator=generator)


def check_switch(label: str, write: Write | None, start: tuple[str, str], end: tuple[str, str],
                 takes_another_region: bool) -> list[str]:
    """Train on the buffers of start, then on the ones of end, and give one line for each problem."""
    problems = []
    with CrucibleNative() as ctx:
        fresh = Loop(ctx, Net(*end, write), new_batches)
        fresh.run(STEPS)
        end_hash, diverged = fresh.state()
    if diverged != 0:
        problems.append(f"{label}: a loop with no change diverges {diverged} times")
    with CrucibleNative() as ctx:
        loop = Loop(ctx, Net(*start, write), new_batches)
        loop.run(STEPS)
        start_hash, diverged = loop.state()
        if diverged != 0:
            problems.append(f"{label}: the loop diverges {diverged} times before the change")
        loop.net.before, loop.net.after = end
        loop.run(STEPS)
        last_hash, diverged = loop.state()
    if diverged != int(takes_another_region):
        problems.append(f"{label}: {diverged} divergences after the change, not {int(takes_another_region)}")
    expected = end_hash if takes_another_region else start_hash
    if last_hash != expected:
        problems.append(f"{label}: the loop replays the region {last_hash:#x}, not {expected:#x}")
    if start_hash == end_hash:
        problems.append(f"{label}: the two programs have one region, so the check shows nothing")
    return problems


def check_batches(label: str, batches: Callable[[int], tuple[torch.Tensor, torch.Tensor]]) -> list[str]:
    """Train on the batches, and give a line when the loop diverges."""
    with CrucibleNative() as ctx:
        loop = Loop(ctx, Net("first", "second", write_in_place), batches)
        loop.run(3 * STEPS)
        _, diverged = loop.state()
    return [f"{label}: {diverged} divergences"] if diverged != 0 else []


def main() -> int:
    """Run each check, and give the exit code."""
    problems = check_switch("one to two", None, ("first", "first"), ("first", "second"), True)
    problems += check_switch("two to one", None, ("first", "second"), ("first", "first"), False)
    for name, write in WRITES.items():
        problems += check_switch(f"{name}, the read after the write", write, ("third", "second"), ("third", "first"),
                                 True)
    problems += check_switch("in place, the read before the write", write_in_place, ("third", "second"),
                             ("first", "second"), True)
    pair = new_batches(0)
    problems += check_batches("a new batch in each step", new_batches)
    problems += check_batches("two batches that trade their places", lambda step: (pair[step % 2], pair[1 - step % 2]))
    for problem in problems:
        print(f"test_storage_switch: {problem}", file=sys.stderr)
    if not problems:
        print(f"test_storage_switch: each change of a storage over {2 * STEPS} steps gives the region that it must")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())

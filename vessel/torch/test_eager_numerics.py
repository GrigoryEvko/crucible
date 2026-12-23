#!/usr/bin/env python3
"""A change of a numerics setting in a replay is a divergence, and the next region has a new hash.

The Vigil records each region under the eager word of PyTorch: the numerics that
the user asks PyTorch for.  The vessel reads the word at the attach and again at
each region entry.  A changed word stops the replay of the region of the old
word, counts one divergence, and the Vigil records the next region under the new
word.

SETTINGS holds one row for each part of the word: the precision of each pair of
a backend and a kind of op, the precision that PyTorch gives to each backend, the
deterministic algorithms, and the flush and the rounding of the floating-point
register of the thread.  HALF_ACCUMULATOR is the row of the float16 accumulator,
which runs only where PyTorch takes the setting.  Each row runs a loop of
aten::add.Tensor under CrucibleNative:

    replay      the loop replays a region of the attach word
    divergence  a change of the setting between two iterations gives one divergence
    new region  the loop replays again, and the region has a new content hash

HOST_CHOICES holds the settings that tell how a host computes an op: the count of
the threads, the switch of oneDNN and the switch of NNPACK.  They stay out of the
word, so a region has one key on each host.  Each row replays a forward whose op
reads the setting, and changes it after the record:

    key         the change gives no divergence, and the region keeps its hash
    bits        each call after the change is a replay, and it has the bits of
                eager PyTorch under the new value

The last line of the test names the rows whose eager bits differ between the two
values on this host.  Only these rows can show a replay of the old value.

MIXES holds programs that set a precision through the earlier and through the
present interface of PyTorch.  Eager PyTorch runs each of them, and only the
getters of the earlier interface raise an error for them:

    open        a session opens under the mix, and its loop replays

Two spellings of one setting give one word: the precision "none" and the
precision "ieee" select the same kernels.

Usage:
    python test_eager_numerics.py

Exit 0 when each check passes, 1 otherwise.
"""

from __future__ import annotations

import ctypes
import platform
import sys
from collections.abc import Callable
from dataclasses import dataclass
from pathlib import Path
from typing import Any

# A caller starts this file by its path, so the vessel directory is not always
# on the import path.
sys.path.insert(0, str(Path(__file__).resolve().parent))

import torch  # noqa: E402
from crucible_native import CrucibleNative, ReplayOutcome, _DispatchLib  # noqa: E402
from torch import nn  # noqa: E402

# One intra-op thread and one inter-op thread.  The instruction count of the
# test is then the same in each run, and the budgets of the test launcher hold.
torch.set_num_threads(1)
torch.set_num_interop_threads(1)

# The most iterations of the loop before its region must replay.
MAX_ITERATIONS = 2_000

# The seed of the inputs and of the weights of a host choice.
SEED = 0

# The calls of a forward before the change of a host choice: its record, its
# verify and its first follows.  Then the calls that the check judges.
WARM_CALLS = 40
JUDGED_CALLS = 3

# The values of <fenv.h>: FE_TONEAREST is 0 on each target of the tree.
FE_TONEAREST = 0
FE_UPWARD = {"x86_64": 0x800, "aarch64": 0x400000}


@dataclass(frozen=True, slots=True)
class Setting:
    """One part of the eager word: its name, the call that changes it, and the call that gives it back."""

    name: str
    change: Callable[[], object]
    restore: Callable[[], object]


def set_rounding(direction: int) -> None:
    """Set the direction of the rounding of the calling thread with fesetround.

    Raises:
        OSError: If the C library refuses the direction
    """
    if ctypes.CDLL("libm.so.6").fesetround(direction) != 0:
        raise OSError(f"fesetround refuses the direction {direction:#x}")


def set_flush(is_flushed: bool) -> None:
    """Set the flush of the denormal floats of the calling thread.

    Raises:
        OSError: If the processor has no such mode
    """
    if not torch.set_flush_denormal(is_flushed):
        raise OSError("the processor has no flush of denormal floats")


def set_half_accumulator(is_permitted: bool) -> None:
    """Permit a float16 dot product of the CPU to add in float16, or take the permission back.

    Raises:
        RuntimeError: If the processor has no float16 arithmetic.  PyTorch refuses the permission on each x86-64 host
    """
    torch._C._set_cpu_allow_fp16_reduced_precision_reduction(is_permitted)


def can_permit_half_accumulator() -> bool:
    """Tell if PyTorch takes the permission of a float16 accumulator on this host."""
    try:
        set_half_accumulator(True)
    except RuntimeError as error:
        if "not supported by the CPU" not in str(error):
            raise
        return False
    set_half_accumulator(False)
    return True


def set_precision(holder: Any, precision: str) -> None:
    """Set the precision of the float32 ops of one holder of torch.backends."""
    holder.fp32_precision = precision


def precision_setting(name: str, holder: Any, change: str, restore: str) -> Setting:
    """Give the setting of the precision of one holder, from the precision restore to the precision change."""
    return Setting(name, lambda: set_precision(holder, change), lambda: set_precision(holder, restore))


BACKENDS = torch.backends

# The start values are those of PyTorch: a cuDNN op can use TF32, and each other op has the full precision.
SETTINGS = (
    precision_setting("cuda matmul", BACKENDS.cuda.matmul, "tf32", "none"),
    precision_setting("cuda convolution", BACKENDS.cudnn.conv, "ieee", "tf32"),
    precision_setting("cuda recurrent layer", BACKENDS.cudnn.rnn, "ieee", "tf32"),
    precision_setting("oneDNN matmul", BACKENDS.mkldnn.matmul, "bf16", "none"),
    precision_setting("oneDNN convolution", BACKENDS.mkldnn.conv, "bf16", "none"),
    precision_setting("oneDNN recurrent layer", BACKENDS.mkldnn.rnn, "tf32", "none"),
    precision_setting("each op of oneDNN", BACKENDS.mkldnn, "bf16", "none"),
    precision_setting("each backend", BACKENDS, "tf32", "none"),
    Setting("deterministic algorithms", lambda: torch.use_deterministic_algorithms(True),
            lambda: torch.use_deterministic_algorithms(False)),
    Setting("flush", lambda: set_flush(True), lambda: set_flush(False)),
    Setting("rounding", lambda: set_rounding(FE_UPWARD[platform.machine()]), lambda: set_rounding(FE_TONEAREST)),
)


# The setting that PyTorch takes only on a processor with float16 arithmetic (can_permit_half_accumulator).
HALF_ACCUMULATOR = Setting("float16 accumulator", lambda: set_half_accumulator(True),
                           lambda: set_half_accumulator(False))


class Total(nn.Module):
    """The sum of a tensor, whose order depends on the count of the threads."""

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Return the sum of the doubled source."""
        return torch.sum(source * 2.0) + 1.0


class Convolve(nn.Module):
    """A convolution that oneDNN, NNPACK and the kernels of PyTorch can each compute."""

    def __init__(self) -> None:
        """Make the layer."""
        super().__init__()
        self.layer = nn.Conv2d(8, 16, 5, padding=2)

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Return the convolution of the source."""
        return torch.tanh(self.layer(source)) + 1.0


@dataclass(frozen=True, slots=True)
class HostChoice:
    """A setting that tells how a host computes an op, and a forward whose op reads it."""

    setting: Setting
    make_model: Callable[[], nn.Module]
    make_input: Callable[[], torch.Tensor]


def make_wide_values() -> torch.Tensor:
    """Give values of a wide range of magnitudes, so another order of the sum gives other bits."""
    return torch.randn(100_003) * torch.exp(torch.randn(100_003) * 4.0)


def make_images() -> torch.Tensor:
    """Give a batch of 16 images, the smallest batch that NNPACK takes."""
    return torch.rand(16, 8, 24, 24)


def select_library(has_onednn: bool, has_nnpack: bool) -> None:
    """Let a convolution run in oneDNN, and in NNPACK when oneDNN is off."""
    BACKENDS.mkldnn.set_flags(has_onednn)
    BACKENDS.nnpack.set_flags(has_nnpack)


HOST_CHOICES = (
    HostChoice(Setting("intra-op threads", lambda: torch.set_num_threads(2), lambda: torch.set_num_threads(1)),
               Total, make_wide_values),
    HostChoice(Setting("oneDNN switch", lambda: select_library(False, True), lambda: select_library(True, True)),
               Convolve, make_images),
    HostChoice(Setting("NNPACK switch", lambda: select_library(False, False), lambda: select_library(False, True)),
               Convolve, make_images),
)


def mix_matmul() -> None:
    """Set the precision of a matmul to medium, and then let cuBLAS use TF32 through the earlier interface."""
    torch.set_float32_matmul_precision("medium")
    BACKENDS.cuda.matmul.allow_tf32 = True


def mix_cudnn() -> None:
    """Give a convolution and a recurrent layer of cuDNN two different precisions."""
    set_precision(BACKENDS.cudnn.conv, "tf32")
    set_precision(BACKENDS.cudnn.rnn, "ieee")


def restore_matmul() -> None:
    """Give a matmul the full precision, in both interfaces."""
    torch.set_float32_matmul_precision("highest")


MIXES = (
    Setting("cuda matmul alone", lambda: set_precision(BACKENDS.cuda.matmul, "tf32"), restore_matmul),
    Setting("each backend alone", lambda: set_precision(BACKENDS, "tf32"), lambda: set_precision(BACKENDS, "none")),
    Setting("medium and then allow_tf32", mix_matmul, restore_matmul),
    Setting("cuDNN convolution alone", mix_cudnn, lambda: set_precision(BACKENDS.cudnn.rnn, "tf32")),
)


def pump_until_replaying(ctx: CrucibleNative, step: Callable[[], None], other_than: int | None = None) -> bool:
    """Run step until the Vigil replays a region whose content hash is not other_than, and give True when it does."""
    for _ in range(MAX_ITERATIONS):
        step()
        if ctx.is_compiled() and ctx.active_content_hash() != other_than:
            return True
        ctx.flush()
    return False


def make_step() -> Callable[[], None]:
    """Give the one op of the loop on two small tensors."""
    first = torch.ones(4)
    second = torch.ones(4)

    def step() -> None:
        """Run the op one time."""
        torch.add(first, second)

    return step


def check_change(setting: Setting) -> list[str]:
    """Give one line for each problem of a change of the setting in a replay."""
    name = setting.name
    step = make_step()
    with CrucibleNative() as ctx:
        if not pump_until_replaying(ctx, step):
            return [f"{name}: replay: the loop does not replay after {MAX_ITERATIONS} iterations"]
        attach_hash = ctx.active_content_hash()
        diverged = ctx.diverged_count()
        region_ops = ctx.active_num_ops()
        setting.change()
        try:
            # The vessel reads the word at the next region entry, which comes
            # at most one iteration of the region later.
            for _ in range(region_ops + 1):
                step()
            problems = []
            if ctx.diverged_count() != diverged + 1:
                problems.append(
                    f"{name}: divergence: the change gives {ctx.diverged_count() - diverged} divergences, not one"
                )
            if not pump_until_replaying(ctx, step, other_than=attach_hash):
                problems.append(
                    f"{name}: new region: no region of the new word replays after {MAX_ITERATIONS} iterations"
                )
            return problems
        finally:
            setting.restore()


def check_host_choice(choice: HostChoice) -> tuple[list[str], bool]:
    """Give one line for each problem of a change of a host choice, and True when the eager bits of the two values differ.

    The setting has its restore value during the record, and its change value during the judged calls.
    """
    name, setting = choice.setting.name, choice.setting
    torch.manual_seed(SEED)
    model = choice.make_model().eval()
    warm, live = choice.make_input(), choice.make_input()
    setting.restore()
    try:
        with torch.no_grad():
            before = model(live)
        with CrucibleNative() as ctx, torch.no_grad():
            ctx.enable_region_replay(model)
            for turn in range(WARM_CALLS):
                model(live if turn % 2 else warm)
                ctx.flush()
            key, diverged = ctx.active_content_hash(), ctx.diverged_count()
            done = ctx.replay_outcomes[ReplayOutcome.DONE]
            setting.change()
            results = [model(live) for _ in range(JUDGED_CALLS)]
            done = ctx.replay_outcomes[ReplayOutcome.DONE] - done
            has_same_key = ctx.active_content_hash() == key and ctx.diverged_count() == diverged
        with torch.no_grad():
            after = model(live)
    finally:
        setting.restore()
        select_library(True, True)
    problems = []
    if not has_same_key:
        problems.append(f"{name}: key: the change ends the replay of the region or changes its hash")
    if done != JUDGED_CALLS:
        problems.append(f"{name}: bits: {done} of {JUDGED_CALLS} calls after the change are replays")
    if not all(torch.equal(result, after) for result in results):
        problems.append(f"{name}: bits: a replay after the change does not have the bits of eager PyTorch")
    return problems, not torch.equal(before, after)


def check_open(mix: Setting) -> list[str]:
    """Give one line when no session opens and replays under a mix of the two interfaces of PyTorch."""
    mix.change()
    try:
        with CrucibleNative() as ctx:
            if not pump_until_replaying(ctx, make_step()):
                return [f"{mix.name}: open: the loop does not replay after {MAX_ITERATIONS} iterations"]
        return []
    except RuntimeError as error:
        return [f"{mix.name}: open: the session does not open: {str(error)[:200]}"]
    finally:
        mix.restore()


def check_spelling() -> list[str]:
    """Give one line when two spellings of the full precision give two words."""
    dispatch = _DispatchLib()
    set_precision(BACKENDS.cuda.matmul, "none")
    set_precision(BACKENDS.mkldnn.matmul, "none")
    unnamed = dispatch.eager_numerics()
    torch.set_float32_matmul_precision("highest")
    named = dispatch.eager_numerics()
    if unnamed == named:
        return []
    return [f"spelling: the precision none gives the word {unnamed:#x}, and the precision ieee gives {named:#x}"]


def main() -> int:
    """Run each check and report."""
    set_flush(False)
    has_half_accumulator = can_permit_half_accumulator()
    settings = (*SETTINGS, HALF_ACCUMULATOR) if has_half_accumulator else SETTINGS
    problems = [line for setting in settings for line in check_change(setting)]
    distinct = []
    for choice in HOST_CHOICES:
        lines, has_distinct_bits = check_host_choice(choice)
        problems += lines
        if has_distinct_bits:
            distinct.append(choice.setting.name)
    problems += [line for mix in MIXES for line in check_open(mix)]
    problems += check_spelling()
    for line in problems:
        print(f"  FAIL: {line}")
    if problems:
        return 1
    print(f"test_eager_numerics: {len(settings)} settings, {len(HOST_CHOICES)} host choices, {len(MIXES)} mixes and the "
          f"spelling pass")
    if not has_half_accumulator:
        print(f"  not run: {HALF_ACCUMULATOR.name}, because PyTorch refuses it on this processor")
    print(f"  the eager bits differ on this host for: {', '.join(distinct) or 'no host choice'}")
    return 0


if __name__ == "__main__":
    sys.exit(main())

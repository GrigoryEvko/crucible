#!/usr/bin/env python3
"""What a try of a plan costs the program: no walk for a region that a scan refuses, and no garbage collection.

    scan        a forward whose region holds a refused op runs with no walk of the pins and
                with no trace of its calls.  The refusal names the same op and the same line
                as a prepare names, and only its first try looks for the line
    line        a try whose forward ran other ops than the region leaves no line for it
    other       a refused region says nothing about a call that runs other ops: the usual
                calls of the model keep their plan, and a model whose reason ends replays
    results     each result of the calls of a refused region is the one of the forward, and
                an error of the forward comes out as it is
    collector   the walk of the pins runs with the garbage collector off.  It is on again
                after each way out, also after an error of the walk and after an error that a
                signal handler raises inside of it, and it stays off when it was off before.
                A walk that leaves many objects causes a collection of the young ones alone
    memory      the walk frees what it drops with no collection, so it holds little more at
                its peak than what the pins keep
    compare     same_bytes gives the answer of same_bits, which compares with the ops of
                PyTorch: for each element type, NaN, the two zeros, views, an alias, tensors
                with no element, another type and another shape.  It judges no sparse and no
                quantized tensor, no conjugate and no negative view and no subclass

Usage:
    python test_plan_start.py [CASE ...]

Exit 0 when each case passes, 1 otherwise.
"""

from __future__ import annotations

import contextlib
import functools
import gc
import itertools
import signal
import sys
import tracemalloc
from collections.abc import Callable, Iterator
from pathlib import Path
from typing import Any
from unittest import mock

import torch
from torch import nn

sys.path.insert(0, str(Path(__file__).resolve().parent))

import crucible_native
from case_runner import run_cases
from crucible_native import CrucibleNative, ForwardTrace, ReplayOutcome, ReplayPins, run_uncollected, same_bits

WIDTH = 8
# The calls up to a sure replay of a new model, and the calls that hold some tries of a refused input.
WARM_CALLS, REFUSED_CALLS = 24, 200


class Gate(nn.Module):
    """A layer that reads a value on the host, writes a buffer in place or takes the rows of a mask while told so."""

    def __init__(self, reason: str) -> None:
        """Make the layer, and keep the reason of the refusal, or none."""
        super().__init__()
        torch.manual_seed(5)
        self.lin = nn.Linear(WIDTH, WIDTH)
        self.register_buffer("total", torch.zeros(WIDTH))
        self.reason = reason

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """The layer, with the op of the reason."""
        result = torch.relu(self.lin(source))
        if self.reason == "host read" and result.sum() < -1.0:
            result = result + 1.0
        if self.reason == "write":
            self.total.add_(1.0)
        if self.reason == "sizes":
            result = result[result > 0.0]
        if self.reason == "error":
            raise ValueError("the forward stops")
        return result * 2.0


# Each reason, the outcome that names it, and a part of the line of the program that causes it.
REASONS: dict[str, tuple[ReplayOutcome, str]] = {
    "host read": (ReplayOutcome.HOST_READ, 'if self.reason == "host read"'),
    "write": (ReplayOutcome.MUTATES_INPUT, "self.total.add_"),
    "sizes": (ReplayOutcome.DYNAMIC_SHAPE, "result[result > 0.0]"),
}


def line_with(text: str) -> int:
    """The number of the first line of this file, after the class Gate begins, that holds a text."""
    lines = Path(__file__).read_text(encoding="utf-8").splitlines()
    first = next(place for place, line in enumerate(lines) if line.startswith("class Gate"))
    return next(place for place, line in enumerate(lines, 1) if place > first and text in line)


@contextlib.contextmanager
def count_steps() -> Iterator[dict[str, int]]:
    """Count the walks, the traces of the calls and the traces of the lines alone that run in the block."""
    counts = {"walks": 0, "traces": 0, "line traces": 0}

    class CountedPins(ReplayPins):
        """Pins that count their walk."""

        def __init__(self, *args: Any) -> None:
            """Count the walk, and run it."""
            counts["walks"] += 1
            super().__init__(*args)

    def make_trace(*args: Any, last_op: int | None = None, **options: Any) -> ForwardTrace:
        """Count a trace by its kind, and make it."""
        counts["traces" if last_op is None else "line traces"] += 1
        return ForwardTrace(*args, last_op=last_op, **options)

    with mock.patch.object(crucible_native, "ReplayPins", CountedPins), mock.patch.object(
            crucible_native, "ForwardTrace", make_trace):
        yield counts


def call_model(ctx: CrucibleNative, model: nn.Module, source: torch.Tensor, calls: int) -> list[torch.Tensor]:
    """Call a model some times, and let the background thread finish after each call."""
    results = []
    for _ in range(calls):
        results.append(model(source))
        ctx.flush()
    return results


def judge_scan() -> list[str]:
    """Call a model with each reason for some tries, and count the steps of the tries."""
    problems = []
    for reason, (outcome, text) in REASONS.items():
        model = Gate(reason).eval()
        with CrucibleNative() as ctx, torch.no_grad(), count_steps() as counts:
            ctx.enable_region_replay(model)
            call_model(ctx, model, torch.randn(4, WIDTH), REFUSED_CALLS)
            tries, told = ctx.prepare_outcomes[outcome], str(ctx.replay_refusal)
            before = ctx.replay_refusals["no region"]
        if tries < 3:
            problems.append(f"{reason}: {tries} tries in {REFUSED_CALLS} calls, so the case shows nothing")
        # A call before the first region runs under the trace, because the scan has no region to read.
        if counts["walks"] > 0 or counts["traces"] > before or counts["line traces"] != 1:
            problems.append(f"{reason}: {tries} tries run {counts}")
        if outcome.name not in told or f"test_plan_start.py:{line_with(text)}" not in told:
            problems.append(f"{reason}: the refusal says {told}, and the line is {line_with(text)}")
    return problems


def judge_line() -> list[str]:
    """Let the first try of a refused region run other ops than the region, and read the line of the next refusal.

    The lines of that try tell nothing of the op, so none of them can stay for the region.
    """
    model, reason = Gate("host read").eval(), "host read"
    scan, tries = crucible_native._DispatchLib.replay_scan, []

    def scan_first(self: Any, *args: Any) -> Any:
        """Scan the region, and take the reason out of the forward of the first try."""
        found = scan(self, *args)
        if found.outcome is ReplayOutcome.HOST_READ:
            tries.append(found.op_index)
            model.reason = "" if len(tries) == 1 else reason
        return found

    with CrucibleNative() as ctx, torch.no_grad(), mock.patch.object(
            crucible_native._DispatchLib, "replay_scan", scan_first):
        ctx.enable_region_replay(model)
        source = torch.randn(4, WIDTH)
        for _ in range(REFUSED_CALLS):
            model(source)
            model.reason = reason
            ctx.flush()
        told, others = str(ctx.replay_refusal), ctx.replay_refusals["other ops"]
    line = line_with(REASONS[reason][1])
    if len(tries) < 2 or others == 0 or f"test_plan_start.py:{line}" not in told:
        return [f"after {len(tries)} tries and {others} with other ops, the refusal says {told}, and the line is {line}"]
    return []


def judge_other() -> list[str]:
    """Let a reason come and go, and count the replays before and after it."""
    problems = []
    for reason in REASONS:
        model, source = Gate("").eval(), torch.randn(4, WIDTH)
        with CrucibleNative() as ctx, torch.no_grad():
            ctx.enable_region_replay(model)
            call_model(ctx, model, source, WARM_CALLS)
            before = ctx.replay_outcomes[ReplayOutcome.DONE]
            model.reason = reason
            call_model(ctx, model, source, WARM_CALLS)
            model.reason = ""
            wanted = model.forward(source)
            between = ctx.replay_outcomes[ReplayOutcome.DONE]
            results = call_model(ctx, model, source, 4 * WARM_CALLS)
            after = ctx.replay_outcomes[ReplayOutcome.DONE]
        if before == 0 or after - between < WARM_CALLS:
            problems.append(f"{reason}: {before} replays before the reason, and {after - between} after it")
        if not all(torch.equal(result, wanted) for result in results):
            problems.append(f"{reason}: a call after the reason gives a wrong result")
    return problems


def judge_results() -> list[str]:
    """Compare the results of a refused model with the ones of a twin, and raise an error in a call of a refused region."""
    problems = []
    for reason in REASONS:
        model, twin = Gate(reason).eval(), Gate(reason).eval()
        with CrucibleNative() as ctx, torch.no_grad():
            ctx.enable_region_replay(model)
            for call in range(REFUSED_CALLS):
                source = torch.randn(4, WIDTH)
                result = model(source)
                with ctx.unrecorded():
                    if not torch.equal(result, twin(source)) or not torch.equal(model.total, twin.total):
                        problems.append(f"{reason}: the call {call} gives a wrong result")
                        break
            ctx.flush()
            tried = ctx.prepare_outcomes[REASONS[reason][0]]
            kept, model.reason, errors = model.reason, "error", 0
            for _ in range(REFUSED_CALLS):
                try:
                    model(source)
                except ValueError as error:
                    errors += str(error) == "the forward stops" and error.__context__ is None
            model.reason = kept
        if tried == 0 or errors != REFUSED_CALLS:
            problems.append(f"{reason}: {tried} tries, and {errors} of {REFUSED_CALLS} errors come out as they are")
    return problems


class StopWalkError(Exception):
    """An error that a walk raises."""


def judge_collector() -> list[str]:
    """Read the state of the collector inside of a step and after each way out of it."""
    problems, inside = [], []

    def finish() -> int:
        """Keep the state of the collector, and give a number."""
        inside.append(gc.isenabled())
        return 7

    def fail() -> None:
        """Keep the state of the collector, and raise an error."""
        inside.append(gc.isenabled())
        raise StopWalkError

    def interrupt() -> None:
        """Keep the state of the collector, and get a signal."""
        inside.append(gc.isenabled())
        signal.raise_signal(signal.SIGINT)

    ways: tuple[tuple[Callable[[], Any], type[BaseException] | None], ...] = (
        (finish, None), (fail, StopWalkError), (interrupt, KeyboardInterrupt))
    for (step, wanted), was_on in itertools.product(ways, (True, False)):
        (gc.enable if was_on else gc.disable)()
        raised = None
        try:
            run_uncollected(step)
        except (StopWalkError, KeyboardInterrupt) as error:
            raised = type(error)
        is_on = gc.isenabled()
        gc.enable()
        if inside.pop() or is_on != was_on or raised is not wanted:
            problems.append(f"{step.__name__} with a collector that was on: {was_on}: it is on after it: {is_on}, and the "
                            f"error is {raised}")
    return problems + judge_young() + judge_walk()


def judge_young() -> list[str]:
    """Let a step leave more objects than a collection waits for, and list the collections after it.

    The counts before the step stand at their limits, so the next collection of
    Python alone would be a full one.
    """
    problems, seen, before = [], [], gc.get_threshold()

    def note(phase: str, info: dict[str, int]) -> None:
        """Keep the generation of a collection."""
        if phase == "start":
            seen.append(info["generation"])

    for was_on, count, wanted in ((True, 500, [0]), (True, 1, []), (False, 500, [])):
        gc.collect()
        gc.callbacks.append(note)
        try:
            gc.set_threshold(100, 1, 1)
            (gc.enable if was_on else gc.disable)()
            kept = run_uncollected(lambda count=count: [[] for _ in range(count)])
            found = list(seen)
        finally:
            gc.callbacks.remove(note)
            gc.set_threshold(*before)
            gc.enable()
        seen.clear()
        if found != wanted or len(kept) != count:
            problems.append(f"a step that leaves {count} objects, with a collector that was on: {was_on}, causes the "
                            f"collections {found}, and {wanted} is right")
    return problems


def judge_walk() -> list[str]:
    """Call a model whose walks raise an error or none, with the collector on and off."""
    problems = []
    for is_failing, was_on in itertools.product((False, True), repeat=2):
        seen: list[bool] = []
        walk = ReplayPins.__init__

        def walk_seen(*args: Any, seen: list[bool] = seen, is_failing: bool = is_failing) -> None:
            """Keep the state of the collector in a walk, and run the walk or stop it."""
            seen.append(gc.isenabled())
            if is_failing:
                raise StopWalkError
            walk(*args)

        model = Gate("").eval()
        with CrucibleNative() as ctx, torch.no_grad(), mock.patch.object(ReplayPins, "__init__", walk_seen):
            ctx.enable_region_replay(model)
            (gc.enable if was_on else gc.disable)()
            for _ in range(WARM_CALLS):
                # The code of this test raises the error, so it comes out as one of the program (is_error_of_session).
                with contextlib.suppress(StopWalkError):
                    model(torch.ones(4, WIDTH))
                ctx.flush()
            is_on = gc.isenabled()
            gc.enable()
        if not seen or any(seen) or is_on != was_on:
            problems.append(f"a walk that fails: {is_failing}, with a collector that was on: {was_on}: the walks see "
                            f"{seen}, and it is on after them: {is_on}")
    return problems


def judge_memory() -> list[str]:
    """Walk a model with the collector off, and compare the peak of the memory with what the pins hold after it."""
    problems = []
    layer = nn.TransformerEncoderLayer(WIDTH, 2, WIDTH, batch_first=True)
    model = nn.Sequential(nn.TransformerEncoder(layer, 4, enable_nested_tensor=False), Gate("")).eval()
    walk = functools.partial(ReplayPins, model, frozenset(), frozenset(), False, None, {}, ())
    # The first walk fills the tables of the process.
    run_uncollected(walk)
    gc.collect()
    tracemalloc.start()
    try:
        before = tracemalloc.get_traced_memory()[0]
        pins = run_uncollected(walk)
        held, peak = (value - before for value in tracemalloc.get_traced_memory())
        garbage = gc.collect()
        freed = held - (tracemalloc.get_traced_memory()[0] - before)
    finally:
        tracemalloc.stop()
    print(f"  a walk of {len(pins.bound)} tensors holds {held >> 10} KB after it, {peak >> 10} KB at its peak, and leaves "
          f"{freed >> 10} KB in {garbage} objects to the collector", flush=True)
    if peak > 32 << 20 or freed > held // 4:
        problems.append(f"a walk takes {peak >> 10} KB, and {freed >> 10} KB of its {held >> 10} KB wait for the collector")
    return problems


class Marked(torch.Tensor):
    """A subclass of a tensor."""


def make_pairs() -> dict[str, tuple[torch.Tensor, torch.Tensor, bool | None]]:
    """Pairs of tensors by a name, each with what same_bytes gives: None for a pair that it does not judge."""
    base = torch.arange(24, dtype=torch.float32).reshape(4, 6)
    nan = torch.tensor([1.0, float("nan")])
    other_nan = torch.tensor([0x3F800000, 0x7FC00001], dtype=torch.int32).view(torch.float32)
    wave = torch.complex(base, -base)
    quantized = torch.quantize_per_tensor(base, 0.5, 0, torch.qint8)
    pairs: dict[str, tuple[torch.Tensor, torch.Tensor, bool | None]] = {
        "NaN and the same NaN": (nan, nan.clone(), True),
        "NaN and another NaN": (nan, other_nan, False),
        "the two zeros": (torch.zeros(3), -torch.zeros(3), False),
        "an alias": (base, base.view(4, 6), True),
        "the object itself": (nan, nan, True),
        "two rows of one storage": (base[1], base[1:2].reshape(6), True),
        "other rows of one storage": (base[1], base[2], False),
        "a view with steps": (base.t(), base.t().clone(), None),
        "a view with steps and other values": (base.t(), base.t() + 1.0, None),
        "an expanded view": (base[:1].expand(4, 6), base[:1].expand(4, 6).clone(), None),
        "a last value that differs": (base, torch.cat([base.reshape(-1)[:-1], torch.tensor([7.0])]).reshape(4, 6), False),
        "another shape": (base, base.reshape(6, 4), False),
        "another count": (base, base[:3], False),
        "another type of the same size": (base, base.view(torch.int32), False),
        "another type of another size": (base, base.double(), False),
        "no element": (torch.empty(0), torch.empty(0), True),
        "no element and another shape": (torch.empty(0, 3), torch.empty(3, 0), False),
        "one number": (torch.tensor(2.5), torch.tensor(2.5), True),
        "a conjugate view": (wave.conj(), wave.conj().resolve_conj(), None),
        "a negative view": (wave.conj().imag, wave.conj().imag.resolve_neg(), None),
        "complex numbers": (wave, wave.clone(), True),
        "a parameter": (nn.Parameter(base.clone()), base, True),
        "a subclass": (base.as_subclass(Marked), base, None),
        "sparse": (base.to_sparse(), base.to_sparse(), None),
        "quantized": (quantized, quantized.clone(), None),
        "a tensor with no memory": (torch.empty(4, device="meta"), torch.empty(4, device="meta"), None),
    }
    for kind in (torch.bool, torch.uint8, torch.int8, torch.int16, torch.int32, torch.int64, torch.uint16, torch.uint32,
                 torch.uint64, torch.float16, torch.bfloat16, torch.float32, torch.float64, torch.complex64,
                 torch.complex128):
        values = torch.arange(1, 40).to(kind)
        changed = values.clone()
        changed[38] = 0
        pairs[f"equal values of {kind}"] = (values, values.clone(), True)
        pairs[f"other values of {kind}"] = (values, changed, False)
    return pairs


def judge_compare() -> list[str]:
    """Compare same_bytes with the wanted answer and with same_bits, in both orders of a pair."""
    problems = []
    with CrucibleNative() as ctx:
        same_bytes = ctx._dispatch.replay_module().same_bytes
        with ctx.unrecorded():
            for name, (left, right, wanted) in make_pairs().items():
                for one, other in ((left, right), (right, left)):
                    given = same_bytes(one, other)
                    if given is not wanted:
                        problems.append(f"{name}: same_bytes gives {given}, and {wanted} is right")
                    if wanted is not None and same_bits(one, other) is not wanted:
                        problems.append(f"{name}: same_bits gives another answer than {wanted}")
                    if name not in ("sparse", "quantized", "a tensor with no memory") and same_bits(
                            one, other, same_bytes) is not same_bits(one, other):
                        problems.append(f"{name}: same_bits gives another answer with same_bytes")
            short = torch.ones(1 << 16)
            short.untyped_storage().resize_(0)
            if same_bytes(short, torch.ones(1 << 16)) is not False or same_bytes(short, short) is not False:
                problems.append("a tensor whose storage holds no byte is equal to another one")
        for wrong in ((), (short,), (short, short, short)):
            try:
                same_bytes(*wrong)
                problems.append(f"same_bytes takes {len(wrong)} arguments")
            except TypeError:
                pass
        if same_bytes(1, short) is not None:
            problems.append("same_bytes judges a number")
    return problems


CASES: dict[str, Callable[[], list[str]]] = {
    "scan": judge_scan,
    "line": judge_line,
    "other": judge_other,
    "results": judge_results,
    "collector": judge_collector,
    "memory": judge_memory,
    "compare": judge_compare,
}


def main(names: list[str]) -> int:
    """Run the named cases, or each one (run_cases)."""
    torch.set_num_threads(1)
    return run_cases("test_plan_start", CASES, names)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

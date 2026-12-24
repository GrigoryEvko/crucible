#!/usr/bin/env python3
"""End-to-end cost of the PyTorch vessel on a real training loop.

What this measures, and why it is not the same as the C++ benches

`bench/baselines/<tier>/record_leaf.json` times `Vigil::dispatch_op` with the ring and
the metadata already in hand.  That is the last step of the per-op path.  The
steps ahead of it -- the Python binding, the ATen dispatcher, the unboxed
recording kernel and the metadata bridge -- are the rest of it, and no figure in
the tree covered them.  This file covers the whole path, from the step a user
writes to the values coming back.

The workloads are models, not one operator

A loop over one tiny operator measures the harness more than the vessel, and it
puts the runtime in a state no user reaches: the Vigil sees a five-op signature,
replays it after a couple of hundred ops, and the recording window is too short
to measure. A model gives the runtime the shape it was built for.

    mlp_train   A four-layer MLP, batch 32, forward, loss, backward, SGD step.
                73 ATen operations per iteration
    mlp_infer   The same model, forward only, under no_grad.
                11 ATen operations per iteration
    add1        One-element add. A microbenchmark, kept because it isolates the
                per-op cost that the models bury under real arithmetic
    add1k       The same add at 1K, 64K and 1M float32 elements. The size sweep
    add64k      separates two causes of the attached arms' cost. A cost that
    add1m       stays flat in nanoseconds as the add grows is in the dispatch
                machinery. A cost that stays a flat fraction of a growing add
                is in the kernel's arithmetic itself

Recording is a startup cost, replay is the steady state

A real loop holds its shapes constant, so the Vigil records the first few
iterations, builds a region, and replays it for the rest of the run. That is why
the two attached arms are not measured the same way:

    INACTIVE   The dispatch key is off. PyTorch alone. This is the control
    RECORD     The first iterations after a fresh attach, while the Vigil still
               records. A startup cost, measured over many attaches because one
               attach only offers a few iterations of it
    COMPILED   The steady state: the Vigil replays the region. One attach offers
               as many iterations as asked, so this arm carries the tail

A fourth arm belongs to a later layer of the runtime. Measured from the source:
`call_recording` in record_kernel.h calls `Op::redispatch` on every path and
then reads only the region entry of the result of `dispatch_op_pure`, so a
replayed operation still executes eagerly and the replay only replaces the ring
append. This tier
therefore cannot beat PyTorch, and a shadow tensor type is what would let a
replayed op return a handle without reaching the kernel. The vessel has no such
type. Nothing here approximates the arm that needs one.

Three arms, separate processes

The dispatch library's schema table is a process-global static, so an arm that
ran after another in one process would read a table the earlier arm filled.
Every (workload, arm) pair runs in a process of its own.

Two processes of one build differ by up to 4 % in the p50 of the compiled arm
of mlp_infer, so a comparison of two builds takes 15 processes or more for each.

The cores of the threads

A Vigil runs five background threads: the thread of its pipeline and the four
stages that drain, detect, build and publish.  The main thread takes the first
core of the affinity of the process.  Each attach starts its Vigil while the
main thread holds the other cores, so the background threads take them as
their mask, and the pipeline pins each stage to its own core of that mask.
Six isolated cores give each thread a core of its own.  No load balancer moves
a thread between isolated cores, so with fewer cores some threads share one,
and with one core all of them share it.  An arm prints the cores of its threads
on standard error, and its host facts hold them.

The lost time

Each timed run of an attached arm reads the wall time and the CPU time of the
main thread around its loop.  The thread CPU time of the kernel leaves out the
steal of the hypervisor, so the difference is the time that the main thread
lost: steal, interrupts and waits behind another thread of its core.  A run
that lost more than LOST_BOUND_NS is not valid.  The arm prints it, and its
report gives the count of such runs and the largest loss.  On a virtual machine
the p99 of a loop rises with the steal of its host, and the p50 stays, so
compare the p99 only of runs with no steal.

Usage

    python3 utils/bin/loop bench --cores 6 --command -- \
        .venv-torch-216/bin/python vessel/torch/bench_e2e.py --workload add1 --arm compiled --emit-json
    taskset -c 88 .venv-torch-216/bin/python vessel/torch/bench_e2e.py
    taskset -c 88 .venv-torch-216/bin/python vessel/torch/bench_e2e.py \
        --workload mlp_train --arm record
    taskset -c 88 .venv-torch-216/bin/python vessel/torch/bench_e2e.py --sweep-only

The pin matters. Refer to the Code Guide, "Measurement discipline". loop bench
claims the isolated cores, one lock for each core (utils/assay/loop/bench.py).
Set CRUCIBLE_BUILD_DIR to the directory holding the libraries under test.

A full run writes bench/baselines/TIER/vessel_e2e.json.  TIER is the hardware
tier of the build under test, the entry CRUCIBLE_HOST_TIER of its CMake cache
(cmake/HostTier.cmake).  --out names a different file.
"""

from __future__ import annotations

import argparse
import contextlib
import dataclasses
import json
import os
import platform
import subprocess
import sys
import time
from pathlib import Path

# bench_e2e.py sits beside crucible_native.py and is run by path, so the
# vessel directory is not already on the import path in every invocation.
sys.path.insert(0, str(Path(__file__).resolve().parent))

RUNS = 10
SEED = 42

# Iterations per run, per workload. Chosen so a run is about a fifth of a
# second: long enough for a stable per-run p50, short enough that ten runs of
# nine (workload, arm) pairs finish in about a minute.
ITERATIONS = {"mlp_train": 1_000, "mlp_infer": 4_000, "add1": 100_000,
              "add1k": 100_000, "add64k": 20_000, "add1m": 1_000}

# The element count of each add workload. One operation per iteration for all
# four, so a per-iteration figure is a per-op figure.
ADD_SIZES = {"add1": 1, "add1k": 1 << 10, "add64k": 1 << 16, "add1m": 1 << 20}

# The model. Small enough that one core runs an iteration in a few hundred
# microseconds, large enough that each operation does real arithmetic: at batch
# 32 and width 128 an addmm takes about 2 us, so the vessel's per-op cost is a
# few percent of it rather than a rounding error on it.
WIDTH = 128
BATCH = 32
DEPTH = 4

# An attach builds a ring and a MetaLog of about 208 MB together and touches
# them for the first time, so the RECORD arm holds its attach count down. It
# takes every iteration a window offers, which is what makes a small count
# enough.
RECORD_ATTACH_BUDGET = {"mlp_train": 40, "mlp_infer": 40, "add1": 80,
                        "add1k": 80, "add64k": 40, "add1m": 20}
RECORD_SAMPLES_PER_RUN = {"mlp_train": 120, "mlp_infer": 200, "add1": 2_000,
                          "add1k": 2_000, "add64k": 600, "add1m": 300}

# The add1 microbenchmark reaches a replayed region after a couple of hundred
# ops, so it is timed in chunks and only chunks the mode brackets are kept.
ADD1_CHUNK = 10
ADD1_KEEP_CHUNKS = 6

# The adds short enough that a mode check between two of them would cost as much
# as the add. The larger adds are timed one at a time, because the Vigil builds
# a region before enough chunks of them pass.
ADD_CHUNKED = {"add1", "add1k"}

# The run-to-run spread of p50 above which the host is judged to be contended
# and the numbers are discarded rather than reported with a caveat.
VARIANCE_GATE = 0.05

# The time that the main thread can lose in one timed run, in nanoseconds,
# before the run is not valid (the lost time).  The bound of the pause check of
# bench/bench_harness.h.
LOST_BOUND_NS = 1_000_000


# =====================================================================
# The cores of the threads
# =====================================================================

@dataclasses.dataclass(frozen=True)
class Placement:
    """The core of the main thread and the cores of the background threads of each Vigil (the cores of the threads).

    main_cpu is None for a process with no CPU in its affinity.  vigil_cpus is empty when the affinity holds one CPU.
    """

    main_cpu: int | None
    vigil_cpus: tuple[int, ...]


def claimed_placement() -> Placement:
    """Split the affinity of the process: its first CPU for the main thread, the other CPUs for each Vigil."""
    cores = tuple(sorted(os.sched_getaffinity(0)))
    if not cores:
        return Placement(None, ())
    return Placement(cores[0], cores[1:])


# The placement of the process, read before any pin of the main thread.
PLACEMENT = claimed_placement()


def pin_main_thread() -> None:
    """Pin the main thread to its core, and print the cores of the threads on standard error."""
    if PLACEMENT.main_cpu is None:
        return
    os.sched_setaffinity(0, {PLACEMENT.main_cpu})
    vigil = list(PLACEMENT.vigil_cpus) or [PLACEMENT.main_cpu]
    print(f"[bench_e2e] main thread on cpu{PLACEMENT.main_cpu}, the background threads of each Vigil on cpus "
          f"{vigil}", file=sys.stderr, flush=True)


@contextlib.contextmanager
def attached(model, optimizer):
    """Attach a Vigil whose background threads start on the cores after the first (the cores of the threads).

    The main thread holds those cores while the Vigil starts, and then it goes back to its own core.

    Args:
        model: The model to attach
        optimizer: The optimizer, or None

    Yields:
        The live controller of attach()
    """
    from crucible_native import attach

    if PLACEMENT.main_cpu is None or not PLACEMENT.vigil_cpus:
        with attach(model, optimizer) as ctx:
            yield ctx
        return
    with contextlib.ExitStack() as stack:
        os.sched_setaffinity(0, PLACEMENT.vigil_cpus)
        try:
            ctx = stack.enter_context(attach(model, optimizer))
        finally:
            os.sched_setaffinity(0, {PLACEMENT.main_cpu})
        yield ctx


class LostTime:
    """The lost time of the main thread in each timed run of an arm (the lost time)."""

    def __init__(self, label: str) -> None:
        """Hold no run yet."""
        self.label = label
        self.lost: list[int] = []

    @contextlib.contextmanager
    def run(self):
        """Read the wall time and the CPU time of the main thread around one timed run, and print a run over the
        bound."""
        wall_before, cpu_before = time.monotonic_ns(), time.thread_time_ns()
        yield
        lost = max(0, (time.monotonic_ns() - wall_before) - (time.thread_time_ns() - cpu_before))
        self.lost.append(lost)
        if lost > LOST_BOUND_NS:
            print(f"[bench_e2e] {self.label} run {len(self.lost)}: the main thread lost {lost / 1e6:.2f} ms, more "
                  f"than {LOST_BOUND_NS / 1e6:g} ms, so the run is NOT VALID", file=sys.stderr, flush=True)

    def report(self) -> dict:
        """The count of the runs over the bound and the largest loss, for the report of the arm."""
        return {"bound_ns": LOST_BOUND_NS,
                "runs_over_bound": sum(1 for lost in self.lost if lost > LOST_BOUND_NS),
                "max_ns": max(self.lost, default=0)}


# =====================================================================
# Statistics
# =====================================================================

def percentile(sorted_samples: list[int], q: float) -> int:
    """Nearest-rank percentile of an already-sorted sample list.

    Args:
        sorted_samples: Samples in ascending order, at least one
        q: The percentile to take, between 0.0 and 1.0

    Returns:
        The sample at the nearest rank
    """
    if not sorted_samples:
        raise ValueError("percentile of an empty sample list")
    rank = int(q * (len(sorted_samples) - 1) + 0.5)
    return sorted_samples[rank]


def median(values: list[float]) -> float:
    """The middle value, or the mean of the two middle values."""
    ordered = sorted(values)
    mid = len(ordered) // 2
    if len(ordered) % 2:
        return ordered[mid]
    return (ordered[mid - 1] + ordered[mid]) / 2.0


def across_runs(per_run: list[list[int]]) -> dict:
    """Reduce a set of runs to one reported row.

    The percentiles come from every sample of every run pooled together, because
    a percentile wants the whole population: the RECORD arm's runs are short,
    and a p99.9 taken inside one of them would be its second-worst sample rather
    than an estimate of anything.

    The variance gate reads the per-run p50 instead. That statistic is stable
    within a short run and independent between runs, which is what a throttling
    check needs.

    Args:
        per_run: The per-iteration samples of each run, at least one run, each
            holding at least one sample

    Returns:
        The reported row, with the p50 spread that the variance gate reads
    """
    pooled = sorted(sample for run in per_run for sample in run)
    p50s = [median(run) for run in per_run]
    p50_median = median(p50s)
    spread = 0.0 if p50_median == 0 else (max(p50s) - min(p50s)) / p50_median

    # A single run has an unmeasured spread, not a zero one, so it cannot
    # satisfy the gate however steady it looks.
    passes = len(per_run) >= 2 and spread <= VARIANCE_GATE

    # The mean holds the cost of a rare slow iteration, such as a sampled
    # follow of the REPLAY arm once in every calls, which the percentiles
    # below p99 do not show.
    return {"p50_ns": percentile(pooled, 0.50),
            "mean_ns": round(sum(pooled) / len(pooled), 1),
            "p99_ns": percentile(pooled, 0.99),
            "p999_ns": percentile(pooled, 0.999),
            "max_ns": pooled[-1],
            "runs": len(per_run),
            "samples_total": len(pooled),
            "samples_per_run_min": min(len(run) for run in per_run),
            "p50_spread": round(spread, 4) if len(per_run) >= 2 else None,
            "gate": 1 if passes else 0}


# =====================================================================
# The timed loop
# =====================================================================
#
# One clock read per iteration, diffed afterwards. On a model that is a
# rounding error: the read costs about 50 ns against an iteration of 40 to 170
# microseconds. On the add1 microbenchmark it is not, which is why that
# workload also reports the floor.

def time_iterations(count: int, step, stamps: list[int], clock) -> None:
    """Fill stamps[0..count] with a reading taken after each step."""
    stamps[0] = clock()
    for i in range(count):
        step()
        stamps[i + 1] = clock()


def time_floor(count: int, stamps: list[int], clock) -> None:
    """Fill stamps[0..count] with the same loop, the step taken out."""
    stamps[0] = clock()
    for i in range(count):
        stamps[i + 1] = clock()


def diffs(stamps: list[int], count: int) -> list[int]:
    """Per-iteration durations from count+1 adjacent timestamps."""
    return [stamps[i + 1] - stamps[i] for i in range(count)]


# =====================================================================
# Workloads
# =====================================================================

def build_workload(kind: str):
    """Build one workload and return what every arm needs to run it.

    Args:
        kind: One of the keys of ITERATIONS

    Returns:
        The model to attach, the optimizer or None, and the callable that
        performs one iteration.  The callable returns the tensor that the
        iteration produces.  The timed loops discard it, and
        test_replay_equivalence.py compares it

    Raises:
        ValueError: If the workload is not one this file defines
    """
    import torch
    import torch.nn as nn

    torch.manual_seed(SEED)

    if kind in ADD_SIZES:
        # No model of its own, but attach wants one. Identity adds no operation
        # to the iteration, because nothing calls it.
        elements = ADD_SIZES[kind]
        left = torch.ones(elements, dtype=torch.float32)
        right = torch.ones(elements, dtype=torch.float32)

        def add_step() -> torch.Tensor:
            """One elementwise add."""
            return left + right

        return nn.Identity(), None, add_step

    layers: list = []
    for index in range(DEPTH - 1):
        layers += [nn.Linear(WIDTH, WIDTH), nn.ReLU()]
        del index
    layers += [nn.Linear(WIDTH, 10)]
    model = nn.Sequential(*layers)
    inputs = torch.randn(BATCH, WIDTH)

    if kind == "mlp_infer":
        model.eval()

        def infer_step() -> torch.Tensor:
            """One forward pass, no autograd."""
            with torch.no_grad():
                return model(inputs)

        return model, None, infer_step

    if kind == "mlp_train":
        target = torch.randn(BATCH, 10)
        optimizer = torch.optim.SGD(model.parameters(), lr=0.01)
        loss_fn = nn.MSELoss()

        def train_step() -> torch.Tensor:
            """One forward pass, backward pass and optimizer step."""
            optimizer.zero_grad(set_to_none=True)
            loss = loss_fn(model(inputs), target)
            loss.backward()
            optimizer.step()
            return loss

        return model, optimizer, train_step

    raise ValueError(f"unknown workload: {kind}")


def count_ops(step) -> int:
    """Count the ATen operations one iteration dispatches.

    Args:
        step: The callable that performs one iteration

    Returns:
        The number of operations, which turns a per-iteration figure into a
        per-op one
    """
    from torch.utils._python_dispatch import TorchDispatchMode

    class Counter(TorchDispatchMode):
        """Counts every operation the dispatcher routes through it."""

        def __init__(self) -> None:
            self.seen = 0

        def __torch_dispatch__(self, func, types, args=(), kwargs=None):
            """Count one operation and let it run."""
            self.seen += 1
            return func(*args, **(kwargs or {}))

    with Counter() as counter:
        step()
    return counter.seen


# =====================================================================
# Arms
# =====================================================================

def arm_inactive(kind: str, runs: int, count: int) -> dict:
    """PyTorch alone, with the dispatch key off.  The control."""
    _model, _optimizer, step = build_workload(kind)
    clock = time.perf_counter_ns
    stamps = [0] * (count + 1)

    for _ in range(min(count, 200)):
        step()                                    # warm the caches

    per_run = []
    for _ in range(runs):
        time_iterations(count, step, stamps, clock)
        per_run.append(diffs(stamps, count))

    out = {"arm": "INACTIVE", "workload": kind, "attached": False,
           "measured": across_runs(per_run),
           "ops_per_iteration": count_ops(step)}

    if kind == "add1":
        floor_runs = []
        for _ in range(runs):
            time_floor(count, stamps, clock)
            floor_runs.append(diffs(stamps, count))
        out["floor"] = across_runs(floor_runs)
    return out


def arm_record(kind: str, runs: int, count: int) -> dict:
    """The first iterations after a fresh attach, while the Vigil records.

    A run takes a fresh Vigil as many times as it needs, because one attach only
    offers the handful of iterations that pass before the background thread
    publishes a region. That is the honest shape of the cost: a real loop pays
    it once at startup, not once per iteration.
    """
    model, optimizer, step = build_workload(kind)
    clock = time.perf_counter_ns
    target = RECORD_SAMPLES_PER_RUN[kind]
    budget = RECORD_ATTACH_BUDGET[kind]
    lost = LostTime(f"RECORD {kind}")

    per_run = []
    attaches = 0
    windows: list[int] = []
    last_state: dict = {}

    for _ in range(runs):
        samples: list[int] = []
        spent = 0
        while len(samples) < target and spent < budget:
            with attached(model, optimizer) as ctx:
                spent += 1
                attaches += 1
                if ctx.is_compiled():
                    raise RuntimeError("the Vigil was already replaying at attach")

                with lost.run():
                    window = record_window(kind, ctx, step, clock, target - len(samples))
                samples += window
                windows.append(len(window))

                last_state = vigil_state(ctx)

        if samples:
            per_run.append(samples)

    if not per_run:
        raise RuntimeError("no iteration completed while the Vigil was recording")

    ordered = sorted(windows)
    return {"arm": "RECORD", "workload": kind, "attached": True,
            "measured": across_runs(per_run),
            "attaches": attaches,
            "samples_per_attach": {"min": ordered[0],
                                   "median": ordered[len(ordered) // 2],
                                   "max": ordered[-1]},
            "lost_time": lost.report(),
            "vigil": last_state}


def record_window(kind: str, ctx, step, clock, want: int) -> list[int]:
    """Time iterations of one attach for as long as the Vigil still records.

    On a model an iteration is many operations, so the mode is checked between
    iterations and a single iteration is the unit that can be filed under one
    mode. On add1 an iteration is one operation and the check would cost more
    than the operation, so that workload is timed in chunks.

    Args:
        kind: The workload being run
        ctx: The live controller
        step: The callable that performs one iteration
        clock: The monotonic nanosecond clock to read
        want: Stop once this many samples are in hand

    Returns:
        The samples taken while the Vigil recorded
    """
    if kind in ADD_CHUNKED:
        return add1_window(ctx, step, clock, want)
    if kind in ADD_SIZES:
        return add_window(ctx, step, clock, want)

    samples: list[int] = []
    previous = clock()
    while len(samples) < want and not ctx.is_compiled():
        step()
        now = clock()
        # The mode is read after the iteration ran. A True here means the
        # iteration straddled the transition, so it belongs to neither mode.
        if not ctx.is_compiled():
            samples.append(now - previous)
        previous = now
    return samples


def add1_window(ctx, step, clock, want: int) -> list[int]:
    """Time chunks of the add1 loop that the recording mode brackets.

    The per-op cost drifts across a window as the caches warm, and windows
    differ in length, so every window contributes the same chunks from the same
    position. A window with too few chunks is skipped rather than part-counted:
    measured, keeping every middle chunk let the window-length mix of a run move
    its p50 to a 6.4% spread and voided the arm.
    """
    stamps = [0] * (ADD1_CHUNK + 1)
    collected: list[list[int]] = []
    while len(collected) < ADD1_KEEP_CHUNKS + 2 and not ctx.is_compiled():
        time_iterations(ADD1_CHUNK, step, stamps, clock)
        if ctx.is_compiled():
            break                                 # the chunk straddles; drop it
        collected.append(diffs(stamps, ADD1_CHUNK))

    if len(collected) < ADD1_KEEP_CHUNKS + 2:
        return []
    kept = [s for c in collected[1:1 + ADD1_KEEP_CHUNKS] for s in c]
    return kept[:want]


def add_window(ctx, step, clock, want: int) -> list[int]:
    """Time single adds of one attach for as long as the Vigil still records.

    A large add runs for microseconds, so the Vigil publishes a region after too
    few of them to fill the chunks that add1_window wants. Here each add is its
    own sample, and the clock brackets the add alone: the mode check sits
    outside the bracket, where it cannot bias an add of a few microseconds.
    """
    samples: list[int] = []
    while len(samples) < want and not ctx.is_compiled():
        before = clock()
        step()
        after = clock()
        # Read after the add. A True here means the add straddled the
        # transition, so it belongs to neither mode.
        if ctx.is_compiled():
            break
        samples.append(after - before)
    return samples


def arm_compiled(kind: str, runs: int, count: int) -> dict:
    """The steady state: the Vigil replays the region.

    A real loop spends all but its first few iterations here, so this is the arm
    whose tail matters. One attach per run offers as many iterations as asked.
    """
    model, optimizer, step = build_workload(kind)
    clock = time.perf_counter_ns
    stamps = [0] * (count + 1)
    lost = LostTime(f"COMPILED {kind}")

    per_run = []
    attaches = 0
    diverged_total = 0
    interrupted = 0
    last_state: dict = {}

    for _ in range(runs):
        with attached(model, optimizer) as ctx:
            attaches += 1
            if not pump_until_replaying(ctx, step, 30.0):
                last_state = vigil_state(ctx)
                continue

            time_iterations(min(count, 100), step, stamps, clock)   # settle

            with lost.run():
                time_iterations(count, step, stamps, clock)
            samples = diffs(stamps, count)

            # A divergence inside the window means some of these iterations
            # recorded rather than replayed. The run is reported as interrupted
            # rather than silently mixed into the steady-state row.
            last_state = vigil_state(ctx)
            if last_state["compiled"]:
                per_run.append(samples)
            else:
                interrupted += 1

            diverged_total += last_state["diverged"]

    if not per_run:
        return {"arm": "COMPILED", "workload": kind, "attached": True,
                "unavailable": "no run completed entirely while the Vigil replayed",
                "attaches": attaches, "runs_interrupted": interrupted,
                "lost_time": lost.report(),
                "vigil": last_state}

    return {"arm": "COMPILED", "workload": kind, "attached": True,
            "measured": across_runs(per_run),
            "attaches": attaches,
            "runs_interrupted_by_a_divergence": interrupted,
            "divergences_over_all_runs": diverged_total,
            "lost_time": lost.report(),
            "vigil": last_state}


def arm_replay(kind: str, runs: int, count: int, follow_every: int | None = None) -> dict:
    """The replay of each forward through the kernels of ATen, with no Python between the ops of the region.

    As the arm COMPILED, with the forward of the model wrapped by
    CrucibleNative.enable_region_replay from the attach on.  The wrap
    replays the whole region in one call of the dispatch library.  Only a
    forward under no_grad replays, so the arm runs only for the workload
    mlp_infer.  follow_every is the every of the sampled follow
    (ReplayFollow), or None for its default, so a row gives the cost of the
    follows at one N.
    """
    if kind != "mlp_infer":
        return {"arm": "REPLAY", "workload": kind, "attached": True,
                "unavailable": "a region replay runs only for a forward under no_grad (mlp_infer)"}
    from crucible_native import ReplayFollow, ReplayOutcome

    follow = ReplayFollow() if follow_every is None else ReplayFollow(every=follow_every)

    model, optimizer, step = build_workload(kind)
    clock = time.perf_counter_ns
    stamps = [0] * (count + 1)
    lost = LostTime(f"REPLAY {kind}")

    per_run = []
    attaches = 0
    replayed = 0
    last_state: dict = {}
    for _ in range(runs):
        with attached(model, optimizer) as ctx:
            attaches += 1
            # The wrap marks the entry of each forward before the Vigil forms
            # its region, so the region starts at the forward.
            ctx.enable_region_replay(model, follow)
            if not pump_until_replaying(ctx, step, 30.0):
                last_state = vigil_state(ctx)
                continue
            done_before = ctx.replay_outcomes[ReplayOutcome.DONE]

            time_iterations(min(count, 100), step, stamps, clock)   # settle

            with lost.run():
                time_iterations(count, step, stamps, clock)
            per_run.append(diffs(stamps, count))
            replayed += ctx.replay_outcomes[ReplayOutcome.DONE] - done_before
            last_state = vigil_state(ctx)

    if not per_run:
        return {"arm": "REPLAY", "workload": kind, "attached": True,
                "unavailable": "no run reached a region to replay", "attaches": attaches,
                "lost_time": lost.report(), "vigil": last_state}

    return {"arm": "REPLAY", "workload": kind, "attached": True,
            "measured": across_runs(per_run),
            "attaches": attaches,
            "replayed_forwards": replayed,
            "follow": {"first": follow.first, "every": follow.every},
            "lost_time": lost.report(),
            "vigil": last_state}


def pump_until_replaying(ctx, step, seconds: float) -> bool:
    """Run the loop until the Vigil replays a region, or the time runs out.

    Args:
        ctx: The live controller
        step: The callable that performs one iteration
        seconds: How long to keep trying

    Returns:
        True when the Vigil replays
    """
    deadline = time.monotonic() + seconds
    while not ctx.is_compiled() and time.monotonic() < deadline:
        for _ in range(20):
            step()
        ctx.flush()
        time.sleep(0.002)            # let the background thread build the region
    return ctx.is_compiled()


def vigil_state(ctx) -> dict:
    """What the Vigil reports about itself, from one read of its status block."""
    status = ctx.status()
    return {"compiled": bool(status.is_compiled),
            "compiled_iterations": status.compiled_iterations,
            "diverged": status.diverged_count,
            "active_num_ops": status.active_num_ops,
            "bg_iterations": status.bg_iterations,
            "boundaries_from_periodicity": status.periodicity_boundaries,
            "boundaries_from_forward_marks": status.forward_mark_boundaries,
            "boundaries_from_step_marks": status.step_mark_boundaries}


ARMS = {"inactive": arm_inactive, "record": arm_record, "compiled": arm_compiled, "replay": arm_replay}


# =====================================================================
# Paired size sweep
# =====================================================================
#
# The add workloads above run each arm in a process of its own, and at 64K
# elements that design measures page placement as much as the vessel: three
# 256 KB buffers fill most of a 1 MB L2, so the add's time depends on which
# physical pages a process happens to get. Measured on the bench host, one
# add.out at 64K took 4.8 us in one process and 6.0 us in another, with each
# process steady to 1% inside itself. A difference of two separate-process
# p50s at that size is therefore mostly a difference of two page layouts.
#
# The sweep pairs the arms instead. One process times INACTIVE, attaches and
# times COMPILED, detaches and times INACTIVE again, all over the same three
# buffers, so the layout cancels in the difference. The second INACTIVE is the
# drift witness: if it moved from the first, something other than the vessel
# changed between them. Several processes repeat the triple, so the difference
# is shown to hold across layouts rather than for one.
#
# The add writes into a preallocated output (add.out). The `+` form allocates
# its output every iteration, and measured at 64K the allocator then handed out
# addresses that alternated the per-run p50 by 10% inside one process.

SWEEP_SIZES = (1, 1 << 10, 1 << 16, 1 << 20)
SWEEP_ITERATIONS = {1: 100_000, 1 << 10: 100_000, 1 << 16: 20_000, 1 << 20: 1_000}
SWEEP_PROCESSES = 5


def build_add_out(elements: int):
    """Build the sweep's add: two float32 inputs added into a fixed output.

    Args:
        elements: The element count of each of the three tensors

    Returns:
        The callable that performs one add
    """
    import torch

    left = torch.ones(elements, dtype=torch.float32)
    right = torch.ones(elements, dtype=torch.float32)
    out = torch.empty(elements, dtype=torch.float32)

    def add_out_step() -> None:
        """One elementwise add into the preallocated output."""
        torch.add(left, right, out=out)

    return add_out_step


def timed_runs(step, runs: int, count: int) -> list[list[int]]:
    """The per-iteration samples of `runs` back-to-back runs of `count` steps."""
    clock = time.perf_counter_ns
    stamps = [0] * (count + 1)
    per_run = []
    for _ in range(runs):
        time_iterations(count, step, stamps, clock)
        per_run.append(diffs(stamps, count))
    return per_run


def sweep_process(elements: int, runs: int, count: int) -> dict:
    """One paired triple: INACTIVE, COMPILED, INACTIVE again, one process.

    Args:
        elements: The element count of the add
        runs: Runs per arm
        count: Adds per run

    Returns:
        The three reduced arms, and the Vigil state at the end of COMPILED
    """
    import torch.nn as nn

    pin_main_thread()
    step = build_add_out(elements)
    for _ in range(min(count, 200)):
        step()                                    # warm the caches

    before = across_runs(timed_runs(step, runs, count))

    with attached(nn.Identity(), None) as ctx:
        if not pump_until_replaying(ctx, step, 30.0):
            return {"elements": elements, "unavailable": "the Vigil never replayed",
                    "vigil": vigil_state(ctx)}
        timed_runs(step, 1, min(count, 100))      # settle
        compiled_runs = timed_runs(step, runs, count)
        # A divergence inside the window would mix recorded adds into the
        # steady-state figure, so it voids the triple rather than hiding in it.
        replayed_throughout = ctx.is_compiled() and ctx.diverged_count() == 0
        state = vigil_state(ctx)
    compiled = across_runs(compiled_runs)

    after = across_runs(timed_runs(step, runs, count))

    return {"elements": elements, "inactive_before": before, "compiled": compiled,
            "inactive_after": after, "replayed_throughout": replayed_throughout,
            "vigil": state}


def spawn_sweep(elements: int, runs: int) -> dict:
    """Run one paired triple in a process of its own and return its report."""
    done = subprocess.run(
        [sys.executable, str(Path(__file__).resolve()),
         "--sweep-size", str(elements), "--runs", str(runs), "--emit-json"],
        capture_output=True, text=True)
    if done.returncode != 0:
        raise RuntimeError(f"sweep {elements} failed:\n{done.stdout}\n{done.stderr}")
    for line in reversed(done.stdout.splitlines()):
        line = line.strip()
        if not line:
            continue
        try:
            return json.loads(line)
        except json.JSONDecodeError:
            continue
    raise RuntimeError(f"sweep {elements} printed no JSON report:\n{done.stdout}")


def run_sweep(runs: int) -> list:
    """Run every size of the sweep, SWEEP_PROCESSES processes each.

    The sizes interleave across the processes rather than running one size to
    the end, so a slow change in the host lands on every size alike.
    """
    by_size: dict[int, list[dict]] = {size: [] for size in SWEEP_SIZES}
    for index in range(SWEEP_PROCESSES):
        for size in SWEEP_SIZES:
            print(f"[bench_e2e] sweep {size} elements, process {index + 1}/"
                  f"{SWEEP_PROCESSES} ...", file=sys.stderr, flush=True)
            by_size[size].append(spawn_sweep(size, runs))
    return sweep_rows(by_size)


def sweep_rows(by_size: dict[int, list[dict]]) -> list:
    """Reduce the paired triples of every size to one row per size.

    The row's figures are medians over the processes of per-process values, so a
    process whose layout made the add slow counts once and does not move the
    row. The gate reads three things: every arm of every process held its
    run-to-run spread, the second INACTIVE stayed within the same bound of the
    first, and the Vigil replayed without a divergence for the whole window.

    Args:
        by_size: The triples of each size, one per process

    Returns:
        One row per size, in size order
    """
    rows = []
    for elements in sorted(by_size):
        triples = [t for t in by_size[elements] if "compiled" in t]
        if not triples:
            rows.append({"name": f"add.out {elements} elements [paired]",
                         "elements": elements, "gate": 0,
                         "_unavailable": "no process reached a replayed region"})
            continue

        base = [t["inactive_before"]["p50_ns"] for t in triples]
        comp = [t["compiled"]["p50_ns"] for t in triples]
        after = [t["inactive_after"]["p50_ns"] for t in triples]
        delta = [c - b for c, b in zip(comp, base)]
        pct = [100.0 * d / b for d, b in zip(delta, base)]
        drift = [abs(a - b) / b for a, b in zip(after, base)]
        spreads = [t[arm]["p50_spread"] for t in triples
                   for arm in ("inactive_before", "compiled", "inactive_after")]

        passes = (len(triples) == len(by_size[elements])
                  and all(s is not None and s <= VARIANCE_GATE for s in spreads)
                  and all(d <= VARIANCE_GATE for d in drift)
                  and all(t["replayed_throughout"] for t in triples))

        rows.append({
            "name": f"add.out {elements} elements [paired: COMPILED - INACTIVE]",
            "elements": elements,
            "inactive_p50_ns": median(base),
            "compiled_p50_ns": median(comp),
            "inactive_after_p50_ns": median(after),
            "overhead_p50_ns": median(delta),
            "overhead_p50_ns_min": min(delta),
            "overhead_p50_ns_max": max(delta),
            "overhead_pct": round(median(pct), 2),
            "overhead_pct_min": round(min(pct), 2),
            "overhead_pct_max": round(max(pct), 2),
            "inactive_p50_ns_across_processes": [min(base), max(base)],
            "inactive_p99_ns": median([t["inactive_before"]["p99_ns"] for t in triples]),
            "compiled_p99_ns": median([t["compiled"]["p99_ns"] for t in triples]),
            "inactive_p999_ns": median([t["inactive_before"]["p999_ns"] for t in triples]),
            "compiled_p999_ns": median([t["compiled"]["p999_ns"] for t in triples]),
            "inactive_max_ns": max(t["inactive_before"]["max_ns"] for t in triples),
            "compiled_max_ns": max(t["compiled"]["max_ns"] for t in triples),
            "worst_arm_p50_spread": round(max(s for s in spreads if s is not None), 4),
            "worst_drift": round(max(drift), 4),
            "processes": len(triples),
            "runs_per_arm": triples[0]["compiled"]["runs"],
            "gate": 1 if passes else 0,
        })
    return rows


# =====================================================================
# Host fingerprint
# =====================================================================

def _read(path: str) -> str:
    """The contents of a file, stripped, or the empty string when unreadable."""
    try:
        with open(path) as handle:
            return handle.read().strip()
    except OSError:
        return ""


def benchtune_state() -> str:
    """Whether the bench-host tuning unit holds the isolated core block.

    An inactive unit means the sibling thread of the bench core is schedulable
    and every number taken on it is void.
    """
    try:
        done = subprocess.run(["systemctl", "is-active", "crucible-benchtune"],
                              capture_output=True, text=True, timeout=10)
        return done.stdout.strip() or "unknown"
    except (OSError, subprocess.SubprocessError):
        return "unknown"


def host_fingerprint() -> dict:
    """Everything about the host that a later comparison has to match."""
    import torch

    model = ""
    for line in _read("/proc/cpuinfo").splitlines():
        if line.startswith("model name"):
            model = line.split(":", 1)[1].strip()
            break

    affinity = sorted(os.sched_getaffinity(0))
    cpu = affinity[0] if len(affinity) == 1 else None

    return {
        "cpu_model": model,
        "cpu_count": os.cpu_count(),
        "isolated_cpus": _read("/sys/devices/system/cpu/isolated"),
        "affinity": affinity if len(affinity) <= 8 else f"{len(affinity)} cpus",
        "pinned_cpu": cpu,
        # The cores of the threads: the main thread,
        # and the background threads of each Vigil.
        "main_cpu": PLACEMENT.main_cpu,
        "vigil_cpus": list(PLACEMENT.vigil_cpus),
        "governor": _read(f"/sys/devices/system/cpu/cpu{cpu}/cpufreq/scaling_governor")
                    if cpu is not None else "",
        # The sibling list of the pinned core is the fact that decides whether
        # the numbers mean anything. A second entry here is a thread sharing the
        # core's execution units, and every sample is then void.
        "pinned_thread_siblings":
            _read(f"/sys/devices/system/cpu/cpu{cpu}/topology/thread_siblings_list")
            if cpu is not None else "",
        "offline_cpus": _read("/sys/devices/system/cpu/offline"),
        "benchtune": benchtune_state(),
        "kernel": platform.release(),
        "torch": torch.__version__,
        "python": platform.python_version(),
        "torch_num_threads": torch.get_num_threads(),
        "build_dir": os.environ.get("CRUCIBLE_BUILD_DIR", "(default search)"),
    }


# =====================================================================
# Arm process
# =====================================================================

def run_one_arm(kind: str, name: str, runs: int, count: int, follow_every: int | None = None) -> dict:
    """Run one (workload, arm) pair in this process and return its report.

    follow_every reaches only the arm REPLAY (arm_replay).
    """
    import torch

    if not time.get_clock_info("perf_counter").monotonic:
        raise RuntimeError("perf_counter is not monotonic on this host")

    # One thread, so no intra-op pool competes for the pinned core.
    torch.set_num_threads(1)
    pin_main_thread()

    report = (arm_replay(kind, runs, count, follow_every) if name == "replay"
              else ARMS[name](kind, runs, count))
    report["host"] = host_fingerprint()
    return report


# =====================================================================
# Hardware counters
# =====================================================================

PERF_EVENTS = ("cycles", "instructions", "L1-dcache-load-misses")


def perf_stat(kind: str, name: str, runs: int, count: int) -> dict:
    """Count cycles, instructions and L1d misses over one arm's process.

    The counters cover the whole process, interpreter startup included, so this
    is a profile of the arm and not a decomposition of one iteration. Read the
    instructions-per-cycle and the miss rate.

    A host with perf_event_paranoid at 2 counts user mode only, which the
    returned names carry as a `:u` suffix.

    Args:
        kind: The workload to run under perf
        name: The arm to run under perf
        runs: Runs to ask that arm for
        count: Iterations per run to ask that arm for

    Returns:
        A map of the counters, or one naming why they are absent
    """
    command = ["perf", "stat", "-x,", "-e", ",".join(PERF_EVENTS),
               sys.executable, str(Path(__file__).resolve()),
               "--workload", kind, "--arm", name, "--runs", str(runs),
               "--iterations", str(count), "--emit-json"]
    try:
        done = subprocess.run(command, capture_output=True, text=True)
    except OSError as err:
        return {"unavailable": f"perf could not be run: {err}"}

    counters: dict[str, float] = {}
    for line in done.stderr.splitlines():
        parts = line.split(",")
        if len(parts) < 3 or not parts[0].strip():
            continue
        try:
            value = float(parts[0])
        except ValueError:
            continue
        counters[parts[2].strip()] = value

    if not counters:
        return {"unavailable": "perf printed no counters"}

    out: dict = {"workload": kind, "arm": name, "events": counters,
                 "paranoid": _read("/proc/sys/kernel/perf_event_paranoid")}
    cycles = next((v for k, v in counters.items() if k.startswith("cycles")), 0.0)
    instructions = next((v for k, v in counters.items()
                         if k.startswith("instructions")), 0.0)
    if cycles:
        out["insn_per_cycle"] = round(instructions / cycles, 3)
    return out


# =====================================================================
# Orchestrator
# =====================================================================

def spawn(kind: str, name: str, runs: int, count: int) -> dict:
    """Run one (workload, arm) pair in a process of its own.

    The schema table of the dispatch library is a process-global static, so two
    arms in one process would not be independent.
    """
    done = subprocess.run(
        [sys.executable, str(Path(__file__).resolve()),
         "--workload", kind, "--arm", name, "--runs", str(runs),
         "--iterations", str(count), "--emit-json"],
        capture_output=True, text=True)
    if done.returncode != 0:
        raise RuntimeError(f"{kind}/{name} failed:\n{done.stdout}\n{done.stderr}")

    # The report is the last line of stdout. Walking back to the last line that
    # parses skips anything a library wrote first, where hunting for a brace
    # would trip over the report's own nested braces.
    for line in reversed(done.stdout.splitlines()):
        line = line.strip()
        if not line:
            continue
        try:
            return json.loads(line)
        except json.JSONDecodeError:
            continue
    raise RuntimeError(f"{kind}/{name} printed no JSON report:\n{done.stdout}")


def row(name: str, summary: dict, ops: int, note: str = "") -> dict:
    """One reported measurement, in the shape record_leaf.json uses.

    Args:
        name: What was measured
        summary: The reduced statistics of the runs
        ops: ATen operations per iteration, which turns the per-iteration
            figures into per-op ones
        note: Anything the reader needs in order not to misread the row

    Returns:
        The row
    """
    out = {"name": name,
           "p50_ns": summary["p50_ns"],
           "p99_ns": summary["p99_ns"],
           "p999_ns": summary["p999_ns"],
           "max_ns": summary["max_ns"],
           "p50_ns_per_op": round(summary["p50_ns"] / ops, 1) if ops else None,
           "ops_per_iteration": ops,
           "runs": summary["runs"],
           "samples_total": summary["samples_total"],
           "p50_spread": summary["p50_spread"],
           "gate": summary["gate"]}
    if note:
        out["_note"] = note
    return out


def delta_row(name: str, arm: dict, control: dict, ops: int) -> dict:
    """What one arm adds over the control, per iteration and per op."""
    a, c = arm["measured"], control["measured"]
    per_iteration = a["p50_ns"] - c["p50_ns"]
    return {"name": name,
            "p50_ns": per_iteration,
            "p99_ns": a["p99_ns"] - c["p99_ns"],
            "p999_ns": a["p999_ns"] - c["p999_ns"],
            "max_ns": None,
            "p50_ns_per_op": round(per_iteration / ops, 1) if ops else None,
            "p50_overhead_pct": round(100.0 * per_iteration / c["p50_ns"], 2)
                                if c["p50_ns"] else None,
            "ops_per_iteration": ops,
            "gate": 1 if (a["gate"] and c["gate"]) else 0,
            "_note": "max is absent: the worst iteration of two arms is not a "
                     "difference"}


def explain_variance(block: list, control: dict) -> None:
    """Say, for each void row, whether the host or the measurement varied.

    The gate cannot tell the two apart on its own. The control can: it runs on
    the same host in the same session, so a control that held its spread is
    evidence that the host was steady and the variance belongs to what the row
    measures. A control that also failed is evidence of the host.

    Args:
        block: The rows of one workload, edited in place
        control: The INACTIVE arm's report for that workload
    """
    steady = control["measured"]["gate"] == 1
    held = control["measured"]["p50_spread"]
    for entry in block:
        if entry.get("name") and entry.get("gate") == 0 \
                and entry.get("p50_spread") is not None:
            if steady:
                entry["_variance"] = (
                    "The spread is in what this row measures, not in the host: "
                    f"the control held {held:.2%} on the same host in the same "
                    "session. Recording races the background thread building "
                    "the region, so its cost varies by nature.")
            else:
                entry["_variance"] = (
                    "The control was void too, so the host was contended and "
                    "this row is void with it. Re-run on a quiet host.")


def workload_block(kind: str, reports: dict[str, dict]) -> list:
    """The rows for one workload: the three arms and the two deltas."""
    control = reports["inactive"]
    ops = control.get("ops_per_iteration", 0)
    block: list = [{"_workload": kind, "ops_per_iteration": ops}]

    block.append(row(f"{kind} [INACTIVE, PyTorch alone]", control["measured"], ops))
    if "floor" in control:
        block.append(row(f"{kind} [harness floor, clock read only]",
                         control["floor"], ops,
                         "the part of every sample that is not the workload"))

    rec = reports["record"]
    block.append(row(f"{kind} [RECORD, first iterations after attach]",
                     rec["measured"], ops,
                     "a startup cost: a real loop pays it once, over "
                     f"{rec.get('attaches')} attaches here because one attach "
                     "offers only the iterations before the region is built"))

    comp = reports["compiled"]
    if "measured" in comp:
        block.append(row(f"{kind} [COMPILED, steady state, region replays]",
                         comp["measured"], ops,
                         "dispatch still reaches the recording kernel and the "
                         "operation still executes eagerly; the replay only "
                         "replaces the ring append"))
    else:
        block.append({"name": f"{kind} [COMPILED, steady state, region replays]",
                      "p50_ns": None, "p99_ns": None, "p999_ns": None,
                      "max_ns": None, "gate": 0,
                      "_unavailable": comp.get("unavailable", "not reached"),
                      "vigil": comp.get("vigil", {})})

    block.append(delta_row(f"{kind}: RECORD - INACTIVE [startup cost per iteration]",
                           rec, control, ops))
    if "measured" in comp:
        block.append(delta_row(
            f"{kind}: COMPILED - INACTIVE [steady-state cost per iteration]",
            comp, control, ops))

    block.append({"_vigil_state": {"record": rec.get("vigil", {}),
                                   "compiled": comp.get("vigil", {})},
                  "_record_samples_per_attach": rec.get("samples_per_attach"),
                  "_compiled_runs_interrupted":
                      comp.get("runs_interrupted_by_a_divergence"),
                  "_compiled_divergences": comp.get("divergences_over_all_runs")})
    explain_variance(block, control)
    return block


def build_document(by_workload: dict[str, dict], runs: int,
                   perf: list[dict] | None,
                   sweep: list | None = None) -> list:
    """Assemble the baseline document.

    The shape follows bench/baselines/<tier>/record_leaf.json: a list whose first
    element carries the commentary and a zeroed template of the fields, and
    whose later elements are the measurements.
    """
    first = next(iter(by_workload.values()))
    host = first["inactive"]["host"]

    header = {
        "_comment": "End-to-end cost of the PyTorch vessel on a real training loop: "
                    "the step a user writes, through the binding, the dispatcher, "
                    "the recording kernel and the Vigil. Every (workload, arm) pair "
                    "runs in its own process, because the dispatch library's schema "
                    "table is a process-global static.",
        "_comment2": f"{runs} runs per pair, one clock read per iteration. The "
                     "percentiles are pooled over every sample of every run; "
                     "p50_spread is the run-to-run spread of the per-run p50, which "
                     "is what the gate reads. max is the worst iteration observed. "
                     "The mean is absent by rule.",
        "_comment3": "A real loop holds its shapes constant, so the Vigil records the "
                     "first iterations and replays the rest. RECORD is therefore a "
                     "startup cost and COMPILED is the steady state, and only the "
                     "latter's tail describes a running job.",
        "_comment4": "gate=1 means the run-to-run spread of p50 stayed at or below "
                     "5%. gate=0 means the host was contended and the row is void.",
        "_comment5": "No fast-path row. Measured from the source: call_recording in "
                     "record_kernel.h calls Op::redispatch on every path and discards "
                     "the result of dispatch_op_pure, so a replayed operation still "
                     "executes eagerly. This tier adds cost rather than removing it. "
                     "A shadow tensor type would let a replayed op return a handle "
                     "without reaching the kernel; the vessel has none, and nothing "
                     "here approximates it.",
        "_comment6": "add1 is a microbenchmark, not a workload. It is kept because it "
                     "isolates the per-op cost that the models bury under real "
                     "arithmetic. Read the models for what the vessel costs a loop.",
        "_comment7": "add1k, add64k and add1m are the same add at 1K, 64K and 1M "
                     "elements, each arm in its own process like every other row. "
                     "At 64K the add's time depends on the physical pages a process "
                     "gets, so those rows measure the page layout as much as the "
                     "vessel. The _size_sweep block pairs the arms in one process "
                     "and is the figure to read for how the cost scales with size.",
        "host": host,
        "name": "", "p50_ns": 0, "p99_ns": 0, "p999_ns": 0, "max_ns": 0, "gate": 0,
    }

    document: list = [header]
    for kind in by_workload:
        document += workload_block(kind, by_workload[kind])

    if sweep:
        document.append({
            "_size_sweep": sweep,
            "_size_sweep_note": "The add at four sizes, each arm paired in one "
                                "process: INACTIVE, then COMPILED, then INACTIVE "
                                "again over the same buffers, so the page layout "
                                "cancels in the difference. Figures are medians over "
                                f"{SWEEP_PROCESSES} processes of per-process p50s. "
                                "A flat overhead in ns across sizes puts the cost in "
                                "the dispatch machinery; a flat overhead in percent "
                                "puts it in the kernel's arithmetic. The add writes "
                                "into a preallocated output, so the allocator is out "
                                "of the loop at every size.",
        })

    if perf:
        document.append({
            "_perf_stat": perf,
            "_perf_note": "Counters over the whole arm process, interpreter startup "
                          "included, so this is a profile of the arm and not a "
                          "per-iteration decomposition. A `:u` suffix means the host "
                          "counts user mode only.",
        })
    return document


# =====================================================================
# The baseline file
# =====================================================================

# The cache entry of the hardware tier of a build (cmake/HostTier.cmake).
TIER_ENTRY = "CRUCIBLE_HOST_TIER"
REPOSITORY = Path(__file__).resolve().parent.parent.parent


def build_tier() -> str:
    """Return the hardware tier of the build under test, or "" when its cache gives none.

    The build is the first directory with a CMake cache in the sequence that
    crucible_native searches for the libraries: CRUCIBLE_BUILD_DIR, then
    build-release.  Its cache entry CRUCIBLE_HOST_TIER holds the tier.
    """
    searched = []
    override = os.environ.get("CRUCIBLE_BUILD_DIR")
    if override:
        searched.append(Path(override) if Path(override).is_absolute() else REPOSITORY / override)
    searched.append(REPOSITORY / "build-release")
    for directory in searched:
        cache = directory / "CMakeCache.txt"
        if not cache.is_file():
            continue
        for line in cache.read_text(encoding="utf-8").splitlines():
            name, _, value = line.partition("=")
            if name.split(":", 1)[0] == TIER_ENTRY:
                return value.strip()
        return ""
    return ""


def baseline_path() -> Path:
    """Return bench/baselines/TIER/vessel_e2e.json for the tier of the build under test.

    Raises:
        SystemExit: If the build under test gives no tier.  Then --out must
            name the file
    """
    tier = build_tier()
    if not tier:
        raise SystemExit("bench_e2e: the CMake cache of the build under test gives no "
                         f"{TIER_ENTRY}, so the baseline file of its tier is unknown.  "
                         "Configure the build again, or give --out")
    return REPOSITORY / "bench" / "baselines" / tier / "vessel_e2e.json"


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--workload", choices=sorted(ITERATIONS),
                        help="run one workload in this process")
    parser.add_argument("--arm", choices=sorted(ARMS),
                        help="run one arm in this process")
    parser.add_argument("--runs", type=int, default=RUNS)
    parser.add_argument("--iterations", type=int, default=0,
                        help="override the per-workload iteration count")
    parser.add_argument("--emit-json", action="store_true",
                        help="print the report as JSON, for the orchestrator")
    parser.add_argument("--out",
                        help="the file to write, else bench/baselines/TIER/vessel_e2e.json "
                             "for the hardware tier of the build under test")
    parser.add_argument("--no-perf", action="store_true",
                        help="skip the hardware-counter table")
    parser.add_argument("--perf-runs", type=int, default=2,
                        help="runs to give each arm under perf")
    parser.add_argument("--sweep-size", type=int, choices=SWEEP_SIZES,
                        help="run one paired triple of the size sweep in this process")
    parser.add_argument("--no-sweep", action="store_true",
                        help="skip the paired size sweep")
    parser.add_argument("--sweep-only", action="store_true",
                        help="run the paired size sweep and print it, write nothing")
    parser.add_argument("--follow-every", type=int, default=None,
                        help="the calls between two sampled follows of the arm REPLAY (ReplayFollow.every)")
    args = parser.parse_args()

    if args.sweep_size:
        import torch
        torch.set_num_threads(1)
        count = args.iterations or SWEEP_ITERATIONS[args.sweep_size]
        report = sweep_process(args.sweep_size, args.runs, count)
        print(json.dumps(report))
        return 0

    if args.sweep_only:
        print(json.dumps(run_sweep(args.runs), indent=2))
        return 0

    if args.arm:
        kind = args.workload or "mlp_train"
        count = args.iterations or ITERATIONS[kind]
        report = run_one_arm(kind, args.arm, args.runs, count, args.follow_every)
        print(json.dumps(report) if args.emit_json
              else json.dumps(report, indent=2))
        return 0

    out = Path(args.out) if args.out else baseline_path()
    kinds = [args.workload] if args.workload else list(ITERATIONS)
    by_workload: dict[str, dict] = {}
    for kind in kinds:
        count = args.iterations or ITERATIONS[kind]
        by_workload[kind] = {}
        for name in ("inactive", "record", "compiled"):
            print(f"[bench_e2e] {kind} / {name} ...", file=sys.stderr, flush=True)
            by_workload[kind][name] = spawn(kind, name, args.runs, count)

    perf = []
    if not args.no_perf:
        # The training loop is the workload the table is for. Its control comes
        # with it, because a counter total means little without one.
        for name in ("record", "compiled", "inactive"):
            print(f"[bench_e2e] perf stat over mlp_train / {name} ...",
                  file=sys.stderr, flush=True)
            perf.append(perf_stat("mlp_train", name, args.perf_runs,
                                  ITERATIONS["mlp_train"]))

    sweep = None if args.no_sweep else run_sweep(args.runs)

    document = build_document(by_workload, args.runs, perf, sweep)
    text = json.dumps(document, indent=2) + "\n"

    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(text)
    print(text)
    print(f"[bench_e2e] wrote {out}", file=sys.stderr)

    voided = [d["name"] for d in document
              if d.get("name") and d.get("gate") == 0]
    if voided:
        print(f"[bench_e2e] VOID (spread > {VARIANCE_GATE:.0%}): {voided}",
              file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())

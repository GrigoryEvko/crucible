#!/usr/bin/env python3
"""Count the instructions of a replayed call, and compare each count with the record replay_work.txt.

The kernels of PyTorch take most of a call, and their work changes with the CPU.  So each row of the record is a
difference: the call of a large model less the call of a small one, for each part that the large one has more.  The code
of this tree gives nearly all of it.

    asked weight   a weight whose sizes the forward asks and that no op reads: its pins and its row
    read weight    a weight of its own for an op, less an op that reads the one weight of the model: the row, the
                   pins and the place in the arguments of the op
    op             an op that makes a view, the cheapest kernel of PyTorch: its arguments, its kernel and its results
    list ops       an op that takes eight tensors in a list and one that gives a list of two, with their kernels
    call           the whole call of a model with one op, with the call of nn.Module and the Python code of the session

The counter counts user instructions, so another program on the host changes no count.  A count more than TOLERANCE over
its row is red, and some rows have a smaller limit (TIGHT_TOLERANCES).  A count under it prints the row to write, and the
change that gained it writes it.

Python keeps the methods of the classes in a cache, and the addresses of the process give each method its place.  In about
one process of eleven, two methods of a call have one place, and each call pays about 750 instructions more.  The other
rows are differences, so this work leaves them.  The row call is a whole call.  So a count over its row is taken again in
fresh processes, and the least one counts.

Usage:
    python test_replay_work.py
    python test_replay_work.py --time       also print the time of each row, for the third column of the record
    python test_replay_work.py --call       print only the count of the row call, as a fresh process of the test does

Exit 0 when each check passes, 1 otherwise.  A host with no counter of instructions checks only the form of the record.
"""

from __future__ import annotations

import os
import statistics
import subprocess
import sys
import time
from collections.abc import Callable
from pathlib import Path
from typing import NamedTuple

# A caller starts this file by its path, so the vessel directory is not always
# on the import path.
VESSEL = Path(__file__).resolve().parent
sys.path[:0] = [str(VESSEL), str(VESSEL.parents[1] / "utils")]

import torch  # noqa: E402
import torch.nn as nn  # noqa: E402
from assay.core import meter  # noqa: E402

from crucible_native import CrucibleNative, ReplayFollow, ReplayOutcome  # noqa: E402

torch.set_num_threads(1)

RECORD = VESSEL / "replay_work.txt"
# The part of a row by which a count can pass it.  The counts of one process differ by at most 1.1 % for the row call,
# and by less than 0.2 % for a large model.
TOLERANCE = 0.02
# The rows whose counts differ by less than 0.2 % between two processes.  The kernels of PyTorch give most of the list
# ops, so a slower walk over a list is a small part of their row.  A cold mark on that walk costs 2.6 % of it.
TIGHT_TOLERANCES = {"op": 0.01, "list ops": 0.01}
# The parts of the small and of the large model, the calls of one count, and the counts of one model.
FEW, MANY = 16, 144
CALLS, COUNTS = 100, 3
# The most fresh processes that count the row call again.
MOST_PROCESSES = 5
# The calls before the plan of a model is proved.
WARM_CALLS = 40
# A sampled follow runs the forward, so no counted call is one.
NO_FOLLOW = ReplayFollow(every=1 << 30)


class Row(NamedTuple):
    """One row of the record.

    Attributes:
        name: The name of the row
        instructions: The user instructions
        nanoseconds: The time on a reserved core, which no test compares
        text: What the row counts
    """

    name: str
    instructions: float
    nanoseconds: float
    text: str


class Asked(nn.Module):
    """A forward that asks each weight for its sizes, and that reads none."""

    def __init__(self, count: int) -> None:
        """Make the weights."""
        super().__init__()
        self.weights = nn.ParameterList(nn.Parameter(torch.rand(4, 4)) for _ in range(count))

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Scale the argument by the sum of the sizes, after some ops."""
        total = sum(weight.shape[0] for weight in self.weights)
        for _ in range(4):
            source = source.view(4)
        return source * total


class Read(nn.Module):
    """A forward with some ops, each with a weight of its own or all with one."""

    def __init__(self, ops: int, weights: int) -> None:
        """Make the weights."""
        super().__init__()
        self.ops = ops
        self.weights = nn.ParameterList(nn.Parameter(torch.rand(4)) for _ in range(weights))

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Add a weight in each op."""
        for index in range(self.ops):
            source = source + self.weights[index % len(self.weights)]
        return source


class Views(nn.Module):
    """A forward with some ops that make a view."""

    def __init__(self, ops: int) -> None:
        """Keep the count of the ops."""
        super().__init__()
        self.ops = ops

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Make a view of the view before it in each op."""
        for _ in range(self.ops):
            source = source.view(4)
        return source.neg()


class Lists(nn.Module):
    """A forward that joins eight tensors and divides the result in two, some times.

    A slower walk over a list is a larger part of a join of eight tensors than of a join of two.
    """

    def __init__(self, count: int) -> None:
        """Keep the count of the pairs of ops."""
        super().__init__()
        self.count = count

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Join the eight parts and divide the result again in each turn."""
        parts = source.split(1) * 2
        for _ in range(self.count):
            halves = torch.cat(parts).split(4)
        return halves[0].neg()


def cost_of_call(model: nn.Module, times: bool) -> float | None:
    """Return the user instructions or the nanoseconds of one replayed call, or None on a host with no counter.

    Work beside the calls, such as a collection of Python, only adds to a count, so the least count is the one of the
    calls.  Other counters can share the hardware of this one.  The host then gives no exact count, and the calls of that
    count ran all the same.

    Raises:
        RuntimeError: A counted call did not replay
    """
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model.eval(), NO_FOLLOW)
        for _ in range(WARM_CALLS):
            model(torch.rand(4))
            ctx.flush()
        source = torch.rand(4)
        before = ctx.replay_outcomes[ReplayOutcome.DONE]
        runs = 0

        def run_calls() -> None:
            """Run the calls of one count or of one time."""
            nonlocal runs
            runs += 1
            for _ in range(CALLS):
                model(source)

        def count_once() -> int | None:
            """Count the instructions of the calls."""
            descriptor = meter.open_instruction_counter(own=True)
            if descriptor is None:
                return None
            run_calls()
            return meter.read_instruction_counter(descriptor)

        def time_once() -> int:
            """Take the time of the calls."""
            start = time.perf_counter_ns()
            run_calls()
            return time.perf_counter_ns() - start

        if times:
            total = statistics.median(time_once() for _ in range(200))
        else:
            total = min((count for count in (count_once() for _ in range(COUNTS)) if count is not None), default=None)
        if ctx.replay_outcomes[ReplayOutcome.DONE] - before != runs * CALLS:
            raise RuntimeError(f"{type(model).__name__}: a counted call did not replay")
    return None if total is None else total / CALLS


def count_call_in_process() -> float | None:
    """Return the count of the row call in a fresh process, or None when its host gives no count."""
    command = [sys.executable, "-E", "-B", str(Path(__file__).resolve()), "--call"]
    answer = subprocess.run(command, capture_output=True, text=True, check=True).stdout.splitlines()[-1]
    return None if answer == "None" else float(answer)


def least_count(first: float | None, limit: float, count_again: Callable[[], float | None]) -> float | None:
    """Return a count that is at most the limit, or the least one of first and of MOST_PROCESSES more counts."""
    for _ in range(MOST_PROCESSES):
        if first is None or first <= limit:
            break
        more = count_again()
        first = first if more is None else min(first, more)
    return first


def cost_of_more(make_model: Callable[[int], nn.Module], times: bool) -> float | None:
    """Return the cost of one part more of a model, from its small and its large form, or None with no counter."""
    small, large = cost_of_call(make_model(FEW), times), cost_of_call(make_model(MANY), times)
    return None if small is None or large is None else (large - small) / (MANY - FEW)


def measure_rows(times: bool = False) -> dict[str, float | None]:
    """Return the cost of each row of the record, or None for each one on a host with no counter."""
    own = cost_of_more(lambda count: Read(count, count), times)
    shared = cost_of_more(lambda count: Read(count, 1), times)
    return {
        "asked weight": cost_of_more(Asked, times),
        "read weight": None if own is None or shared is None else own - shared,
        "op": cost_of_more(Views, times),
        "list ops": cost_of_more(Lists, times),
        "call": cost_of_call(Views(1), times),
    }


def read_record(text: str) -> dict[str, Row]:
    """Return the rows of a record: NAME | INSTRUCTIONS | NANOSECONDS | TEXT, with a comment after each number sign.

    Raises:
        ValueError: A line has another form
    """
    rows = {}
    for line in text.splitlines():
        if not line or line.startswith("#"):
            continue
        name, instructions, nanoseconds, words = (cell.strip() for cell in line.split("|"))
        rows[name] = Row(name, float(instructions), float(nanoseconds), words)
    return rows


def compare(rows: dict[str, Row], counts: dict[str, float | None]) -> tuple[list[str], list[str]]:
    """Return the problems of the counts beside the record, and a note for each count that is under its row."""
    problems, notes = [], []
    if rows.keys() != counts.keys():
        problems.append(f"the record has the rows {sorted(rows)}, and the test counts {sorted(counts)}")
        return problems, notes
    for name, count in counts.items():
        if count is None:
            continue
        kept, tolerance = rows[name].instructions, TIGHT_TOLERANCES.get(name, TOLERANCE)
        if count > kept * (1 + tolerance):
            problems.append(f"{name}: {count:,.0f} instructions, and the record keeps {kept:,.0f}")
        elif count < kept * (1 - tolerance):
            notes.append(f"{name}: {count:,.0f} instructions, less than the {kept:,.0f} of the record.  Write the new row")
    return problems, notes


def judge_compare() -> list[str]:
    """Compare made counts with a made record: a count over the row is red, one under it is a note."""
    problems = []
    for name, wanted in (("call", {100.0: (0, 0), 101.9: (0, 0), 103.0: (1, 0), 97.0: (0, 1), None: (0, 0)}),
                         ("op", {100.0: (0, 0), 100.9: (0, 0), 101.9: (1, 0), 98.5: (0, 1)})):
        rows = {name: Row(name, 100.0, 1.0, "")}
        given = {count: compare(rows, {name: count}) for count in wanted}
        found = {count: (len(reds), len(notes)) for count, (reds, notes) in given.items()}
        if found != wanted:
            problems.append(f"the compare of the row {name} gives {found}, not {wanted}")
        if not compare(rows, {"another row": 1.0})[0]:
            problems.append("a record with other rows is no problem")
    return problems


def judge_least_count() -> list[str]:
    """Count again with made counts: only a count over the limit is taken again, and the first one below it ends that."""
    problems = []
    for given, wanted, takes in (((100.0,), 100.0, 0), ((None,), None, 0), ((110.0, 100.0), 100.0, 1),
                                 ((110.0, None, 109.0, 99.0), 99.0, 3), ((110.0, *[108.0] * 9), 108.0, MOST_PROCESSES)):
        later = iter(given[1:])
        left = len(given) - 1
        found = least_count(given[0], 102.0, lambda: next(later))
        taken = left - len(list(later))
        if (found, taken) != (wanted, takes):
            problems.append(f"the counts {given} give {found} after {taken} more, not {wanted} after {takes}")
    return problems


def main() -> int:
    """Count, compare and report."""
    if "--call" in sys.argv[1:]:
        print(cost_of_call(Views(1), times=False))
        return 0
    problems = judge_compare() + judge_least_count()
    rows, counts = read_record(RECORD.read_text()), measure_rows()
    if "call" in rows:
        limit = rows["call"].instructions * (1 + TOLERANCE)
        counts["call"] = least_count(counts["call"], limit, count_call_in_process)
    found, notes = compare(rows, counts)
    problems += found
    for name, count in counts.items():
        print(f"{name}: " + ("no counter on this host" if count is None else f"{count:,.1f} instructions"))
    if "--time" in sys.argv[1:]:
        for name, nanoseconds in measure_rows(times=True).items():
            print(f"{name}: {nanoseconds:,.1f} ns on the CPUs {sorted(os.sched_getaffinity(0))[:4]}")
    for line in notes:
        print(f"  NOTE: {line}")
    for line in problems:
        print(f"  FAIL: {line}")
    if problems:
        return 1
    print("test_replay_work: each count is in its row")
    return 0


if __name__ == "__main__":
    sys.exit(main())

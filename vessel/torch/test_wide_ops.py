#!/usr/bin/env python3
"""The record of an op holds each of its tensors, up to 4,096 inputs and 4,096 outputs.

A frame of the record stack holds 32 records.  An op with more tensors keeps
them in a run of the heap (crucible/OpRecords.h).  Each check records a loop
until the Vigil activates a region, and reads the region back from a .crtrace
file:

    inputs        aten::cat of 32, 33, 64, 65, 128, 129 and 4,096 tensors through
                  its unboxed kernel, and a boxed op with a list of 33 and of 300
                  tensors.  Input i has i + 1 elements, so the records tell a
                  missing tensor and a wrong order
    results       aten::split_with_sizes into 31, 32 and 300 pieces, aten::unbind
                  into 4,096 rows, and a boxed op that gives 33 and 300 tensors
    both sides    a fused update of 40 tensors, whose kernel runs one op for each
                  tensor between the record of the inputs and the dispatch
    wide inside   a boxed op with 50 inputs and 50 results whose kernel runs
                  aten::cat of 60 tensors, so two runs are open at one time
    past ports    aten::cat of 4,100 tensors holds 4,096 inputs and its result, and
                  the guard word of the op changes with the shape of the last
                  tensor
    an error      aten::cat of 40 tensors of wrong shapes raises.  The ops after it
                  have the records of their own tensors, and the region of a loop
                  after it holds the same ops as in a session with no error
    the mode      CrucibleMode gives the same op record and the same tensor
                  fields for each of the ops above with no op inside

Usage:
    python test_wide_ops.py

Exit 0 when each check passes, 1 otherwise.
"""

from __future__ import annotations

import functools
import sys
import tempfile
from collections.abc import Callable
from pathlib import Path

# A caller starts this file by its path, so the vessel directory is not always
# on the import path.
sys.path.insert(0, str(Path(__file__).resolve().parent))

import torch  # noqa: E402

# The import sets one intra-op thread and one inter-op thread.
from test_mode_entries import Rule, entry_fields, region_of  # noqa: E402
from test_record_coverage import TraceOp, schema_hash  # noqa: E402

from crucible_native import CrucibleMeta  # noqa: E402

# The most inputs and the most outputs of an op (kMaxOpInputs of crucible/OpRecords.h).
MOST_PORTS = 4096

Step = Callable[[], None]


def total_of(parts: list[torch.Tensor]) -> torch.Tensor:
    """The CPU kernel of crucible_wide::total: the count of the tensors."""
    return torch.full((1,), float(len(parts)))


def pieces_of(source: torch.Tensor, count: int) -> list[torch.Tensor]:
    """The CPU kernel of crucible_wide::pieces: count new tensors, and piece i has i + 1 elements."""
    del source
    return [torch.zeros(extent) for extent in range(1, count + 1)]


def both_of(parts: list[torch.Tensor]) -> list[torch.Tensor]:
    """The CPU kernel of crucible_wide::both: a join of 60 tensors, and one new tensor for each input."""
    torch.cat(SIXTY)
    return [torch.zeros(part.numel() + 1) for part in parts]


# The library lives for the process.  Its operators are outside the table of
# aten_op_table.h, so the boxed fallback records them.
LIBRARY = torch.library.Library("crucible_wide", "DEF")
LIBRARY.define("total(Tensor[] parts) -> Tensor")
LIBRARY.impl("total", total_of, "CPU")
LIBRARY.define("pieces(Tensor source, int count) -> Tensor[]")
LIBRARY.impl("pieces", pieces_of, "CPU")
LIBRARY.define("both(Tensor[] parts) -> Tensor[]")
LIBRARY.impl("both", both_of, "CPU")


def rows(count: int, first: int = 1) -> list[torch.Tensor]:
    """Return count tensors with first, first + 1, ... elements."""
    return [torch.ones(extent) for extent in range(first, first + count)]


SIXTY = rows(60, first=200)
SOURCE = torch.arange(6.0)


def sizes_of(op: TraceOp) -> tuple[list[int], list[int]]:
    """Return the count of the elements of each input and of each output in the records of an op of vectors."""
    extents = [CrucibleMeta.from_buffer_copy(meta).sizes[0] for meta in op.metas]
    return extents[:op.num_inputs], extents[op.num_inputs:]


def judge_sizes(label: str, op: TraceOp, inputs: list[int], outputs: list[int]) -> list[str]:
    """Return a problem for each side of an op whose records are not the ones of these vectors."""
    problems = []
    for side, found, expected in zip(("inputs", "outputs"), sizes_of(op), (inputs, outputs)):
        if found != expected:
            first = next((place for place, pair in enumerate(zip(found, expected)) if pair[0] != pair[1]),
                         min(len(found), len(expected)))
            problems.append(f"{label}: the record holds {len(found)} {side}, not {len(expected)}, and the first wrong "
                            f"place is {first}")
    return problems


def first_op(label: str, step: Step, name: str, directory: Path, kind: str = "native") -> TraceOp:
    """Return the first op of this name in the region of a loop of step, under the native session or the mode."""
    region = region_of(kind, Rule(label, step), directory, label.replace(" ", "-"))
    if region is None:
        raise RuntimeError(f"{label}: the loop gives no region under the session {kind}")
    wanted = schema_hash(name)
    found = [op for op in region.ops if op.schema_hash == wanted]
    if not found:
        raise RuntimeError(f"{label}: the region of {len(region.ops)} ops holds no {name}")
    return found[0]


class Case:
    """One wide op: its step, its name, and the elements of each input and of each output."""

    def __init__(self, step: Step, name: str, inputs: list[int], outputs: list[int], has_op_inside: bool = False):
        """Keep the parts of the case."""
        self.step = step
        self.name = name
        self.inputs = inputs
        self.outputs = outputs
        self.has_op_inside = has_op_inside


def join_case(count: int) -> Case:
    """Return the case of aten::cat of count tensors."""
    parts = rows(count)
    extents = [part.numel() for part in parts]
    return Case(lambda: torch.cat(parts), "aten::cat", extents, [sum(extents)])


def split_case(count: int) -> Case:
    """Return the case of a split into count pieces."""
    pieces = [1 + place % 7 for place in range(count)]
    whole = torch.ones(sum(pieces))
    return Case(lambda: torch.split_with_sizes(whole, pieces), "aten::split_with_sizes", [sum(pieces)], pieces)


def unbind_case(count: int) -> Case:
    """Return the case of the rows of a matrix of count rows.  Its one scalar stays below the most of the C entry."""
    whole = torch.ones(count, 2)
    return Case(lambda: torch.unbind(whole), "aten::unbind.int", [count], [2] * count)


def total_case(count: int) -> Case:
    """Return the case of a boxed op with a list of count tensors."""
    parts = rows(count)
    return Case(lambda: torch.ops.crucible_wide.total(parts), "crucible_wide::total",
                [part.numel() for part in parts], [1])


def pieces_case(count: int) -> Case:
    """Return the case of a boxed op that gives count tensors, which its kernel makes with other ops."""
    return Case(lambda: torch.ops.crucible_wide.pieces(SOURCE, count), "crucible_wide::pieces", [SOURCE.numel()],
                list(range(1, count + 1)), has_op_inside=True)


def update_case(count: int) -> Case:
    """Return the case of a fused update in place, whose kernel runs one op for each tensor."""
    parts = rows(count)
    extents = [part.numel() for part in parts]
    return Case(lambda: torch._foreach_add(parts, 1.0), "aten::_foreach_add.Scalar", extents, extents,
                has_op_inside=True)


def both_case(count: int) -> Case:
    """Return the case of a boxed op with count inputs and count results, with another wide op inside."""
    parts = rows(count)
    extents = [part.numel() for part in parts]
    return Case(lambda: torch.ops.crucible_wide.both(parts), "crucible_wide::both", extents,
                [extent + 1 for extent in extents], has_op_inside=True)


def cases() -> dict[str, Case]:
    """Return each case by its label."""
    found = {f"cat of {count}": join_case(count) for count in (32, 33, 64, 65, 128, 129, MOST_PORTS)}
    found |= {f"split into {count}": split_case(count) for count in (31, 32, 300)}
    found[f"unbind into {MOST_PORTS}"] = unbind_case(MOST_PORTS)
    found |= {f"boxed list of {count}": total_case(count) for count in (33, 300)}
    found |= {f"boxed results of {count}": pieces_case(count) for count in (33, 300)}
    found["fused update of 40"] = update_case(40)
    found["wide op inside"] = both_case(50)
    return found


def judge_mode(label: str, native: TraceOp, step: Step, name: str, directory: Path) -> list[str]:
    """Return a problem for each field of an op whose entry under the mode is not the one of the native session."""
    expected = entry_fields(native)
    found = entry_fields(first_op(label, step, name, directory, kind="mode"))
    return [f"{label}: the {field} differs between the mode and the native session"
            for field in expected if expected[field] != found[field]]


def check_cases(directory: Path) -> list[str]:
    """Return the problems of each case under the native session, and of the mode for an op with no op inside."""
    problems = []
    for label, case in cases().items():
        native = first_op(label, case.step, case.name, directory)
        problems += judge_sizes(label, native, case.inputs, case.outputs)
        if not case.has_op_inside:
            problems += judge_mode(label, native, case.step, case.name, directory)
    inner = first_op("wide op inside", both_case(50).step, "aten::cat", directory)
    return problems + judge_sizes("cat inside of a wide op", inner, [part.numel() for part in SIXTY],
                                  [sum(part.numel() for part in SIXTY)])


def check_past_ports(directory: Path) -> list[str]:
    """Return the problems of an op with more inputs than the ports: its records, and its guard word."""
    problems, words = [], []
    parts = rows(MOST_PORTS + 4)
    for last in (1, 2):
        step_parts = parts[:-1] + [torch.ones(last)]
        label = f"cat past the ports with {last} at the end"
        step = functools.partial(torch.cat, step_parts)
        op = first_op(label, step, "aten::cat", directory)
        problems += judge_sizes(label, op, [part.numel() for part in parts[:MOST_PORTS]],
                                [sum(part.numel() for part in step_parts)])
        problems += judge_mode(label, op, step, "aten::cat", directory)
        words.append(entry_fields(op)["guard word"])
    if words[0] == words[1]:
        problems.append("past the ports: two ops that differ only in the last input have one guard word")
    return problems


def check_error(directory: Path) -> list[str]:
    """Return the problems of a loop after a wide op that raises inside of the session."""
    bad = [torch.ones(2, 3 + place) for place in range(40)]
    parts = rows(35)
    did_raise = []

    def clean() -> None:
        """Run one narrow op and one wide op."""
        torch.mul(SOURCE, 2.0)
        torch.cat(parts)

    def raising() -> None:
        """Raise one time in the session, and run the ops of clean."""
        if not did_raise:
            try:
                torch.cat(bad)
            except RuntimeError:
                did_raise.append(True)
        clean()

    after = region_of("native", Rule("after an error", raising), directory, "after-error")
    alone = region_of("native", Rule("no error", clean), directory, "no-error")
    if not did_raise:
        return ["an error: aten::cat of 40 tensors of wrong shapes raised nothing"]
    if after is None or alone is None:
        return ["an error: a loop gives no region"]
    wanted = {entry_fields(op)["guard word"]: entry_fields(op) for op in alone.ops}
    return [f"an error: the region holds an op with {op.num_inputs} inputs that the loop with no error lacks"
            for op in after.ops if wanted.get(entry_fields(op)["guard word"]) != entry_fields(op)]


def main() -> int:
    """Run each check, and return 0 when no check has a problem."""
    with tempfile.TemporaryDirectory(prefix="crucible-wide-ops-") as scratch, torch.no_grad():
        directory = Path(scratch)
        problems = check_cases(directory) + check_past_ports(directory) + check_error(directory)
    for problem in problems:
        print(f"  FAIL: {problem}")
    if problems:
        return 1
    print(f"test_wide_ops: each check passed, for {len(cases())} ops")
    return 0


if __name__ == "__main__":
    sys.exit(main())

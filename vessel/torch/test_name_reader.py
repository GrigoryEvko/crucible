#!/usr/bin/env python3
"""The reader of names sees each name that code asks of a tensor in a trace, and it leaves each class as it was.

The reader puts its own slot and another version tag into torch.Tensor and into
each class that derives from it, for the time of one trace (name_reader.h).

    names      the reader tells each name that the trace does not know: a read, a
               read by C code, a computed name, a read of a parameter, of a subclass
               and of a class with its own __getattribute__, also when a program
               gave torch.Tensor one before the trace.  The value and the error are
               the ones of Python
    ways out   the slot, the tag and the count of the tags of each class are the
               same after a trace that ends, that ends with an error and that holds
               another trace.  The slot is the same after the end of a session,
               which writes the class itself
    dead class CPython holds no address of a class that changed in a trace and
               that the program freed after it
    hot code   bytecode that CPython specialized in one trace gives the new value
               after a change of the class, for a read, a write, a subscript, a
               truth value and a length
    change     a change of the class in a trace gives its event, and the first tag
               does not come back
    threads    a read of another thread gives the right value, and no trace of
               this thread hears of it.  Two threads can trace at one time
    late trace a trace that starts in another one gives the reader to a class that
               the first trace did not see, and the first one still tells its miss

Usage:
    python test_name_reader.py [CASE ...]

Exit 0 when each case passes, 1 otherwise.
"""

from __future__ import annotations

import contextlib
import ctypes
import gc
import operator
import sys
import threading
import types
import weakref
from collections.abc import Callable
from pathlib import Path
from typing import Any

import torch
from torch import nn

sys.path.insert(0, str(Path(__file__).resolve().parent))

from case_runner import run_cases
from crucible_native import CrucibleNative, ReplayOutcome, _DispatchLib

WIDTH = 8
CALLS = 40
# The bytes from the start of a type object of CPython 3.14 to its fields tp_getattro, tp_version_tag and
# tp_versions_used.
GETATTRO, VERSION_TAG, VERSIONS_USED = 144, 384, 410
# The names that a trace of this test does not tell.
KNOWN = frozenset({"__class__", "__dict__", "__torch_function__", "as_subclass", "dtype", "shape", "view"})


class Marked(torch.Tensor):
    """A subclass of a program."""


class Guarded(torch.Tensor):
    """A subclass that reads each name in Python code of its own."""

    asked: list[str] = []

    def __getattribute__(self, name: str) -> Any:
        """Keep the name, and read it."""
        Guarded.asked.append(name)
        return super().__getattribute__(name)


CLASSES = (torch.Tensor, nn.Parameter, nn.Buffer, Marked, Guarded)


def fields_of(cls: type) -> tuple[int, int, int]:
    """The slot, the tag and the count of the tags of a class."""
    place = id(cls)
    return (ctypes.c_uint64.from_address(place + GETATTRO).value,
            ctypes.c_uint32.from_address(place + VERSION_TAG).value,
            ctypes.c_uint16.from_address(place + VERSIONS_USED).value)


def warm_classes() -> list[tuple[int, int, int]]:
    """Give each class a tag, and return the fields of each one."""
    for cls in CLASSES:
        for _ in range(4):
            cls.__name__, getattr(cls, "shape"), hasattr(cls, "a name of no one")
    return [fields_of(cls) for cls in CLASSES]


def module() -> types.ModuleType:
    """The replay module."""
    return _DispatchLib().replay_module()


class Names:
    """A trace of names alone, which keeps the pairs of the class and the name."""

    def __init__(self) -> None:
        """Keep no name yet."""
        self.asked: list[tuple[str, str]] = []
        self.saw_each = False

    def __enter__(self) -> Names:
        """Start the reader."""
        if not module().read_names(id(self), KNOWN, self.keep):
            raise RuntimeError("the reader does not start")
        return self

    def __exit__(self, *_: object) -> None:
        """End the reader."""
        self.saw_each = module().end_names(id(self))

    def keep(self, tensor: torch.Tensor, name: str) -> None:
        """Keep a name.  The function asks the tensor for another name itself, which no trace of the thread hears."""
        if tensor._use_count() > 0:
            self.asked.append((type(tensor).__name__, name))


def judge_names() -> list[str]:
    """Ask tensors of each class for names in each way."""
    plain, parameter = torch.ones(2), nn.Parameter(torch.ones(2))
    marked, guarded = torch.ones(2).as_subclass(Marked), torch.ones(2).as_subclass(Guarded)
    problems = []
    Guarded.asked.clear()
    with Names() as names:
        values = [plain._version, operator.attrgetter("_version")(plain), getattr(plain, "_ver" + str("sion")),
                  parameter._version, marked._version, guarded._version, getattr(plain, "gone", 7)]
        try:
            plain.absent
            problems.append("a read of an absent name raises no error")
        except AttributeError as error:
            if "absent" not in str(error):
                problems.append(f"the error is {error}")
        sizes = plain.shape, plain.view(2).dtype
    wanted = [("Tensor", "_version")] * 3 + [("Parameter", "_version"), ("Marked", "_version"), ("Guarded", "_version"),
                                             ("Tensor", "gone"), ("Tensor", "absent")]
    if names.asked != wanted:
        problems.append(f"the names are {names.asked}")
    if values != [0, 0, 0, 0, 0, 0, 7] or sizes != (torch.Size([2]), torch.float32):
        problems.append(f"the values are {values} and {sizes}")
    if "_version" not in Guarded.asked or not names.saw_each:
        problems.append("the own __getattribute__ of a class did not run, or the reader missed a name")
    return problems + judge_patched_class()


def judge_patched_class() -> list[str]:
    """Trace while torch.Tensor holds a __getattribute__ of a program."""
    plain, seen = torch._C.TensorBase.__getattribute__, []

    def read(tensor: torch.Tensor, name: str) -> Any:
        """Keep the name of the program, and read it."""
        seen.append(name)
        return plain(tensor, name)

    tensor = torch.ones(2)
    torch.Tensor.__getattribute__ = read
    try:
        # CPython gives the class a simpler slot at its first read, so this trace must say that it can miss a name.
        with Names() as first:
            tensor._version
        with Names() as names:
            value = tensor._version
        after = tensor.shape
    finally:
        del torch.Tensor.__getattribute__
    is_right = value == 0 and after == (2,) and names.asked == [("Tensor", "_version")] and names.saw_each
    # The function of the trace reads _use_count through the class of the program.
    seen = [name for name in seen if name != "_use_count"]
    return [] if is_right and not first.saw_each and seen == ["_version", "_version", "shape"] else [
        f"with a patched class, the reader has {names.asked}, {first.saw_each} and {names.saw_each}, and the program "
        f"{seen}"]


def judge_ways_out() -> list[str]:
    """Look at the fields of each class after each end of a trace."""
    problems = []
    before = warm_classes()

    def compare(way: str) -> None:
        """Compare the fields with the first ones."""
        after = [fields_of(cls) for cls in CLASSES]
        if after != before:
            problems.append(f"{way}: the fields of the classes are {after}, and they were {before}")

    for _ in range(1500):
        with Names():
            torch.ones(1).shape
    compare("1500 traces")
    try:
        with Names():
            torch.ones(1)._version
            raise ValueError("an error of the forward")
    except ValueError:
        pass
    compare("a trace with an error")
    with Names() as outer:
        with Names() as inner:
            torch.ones(1)._version
        if fields_of(torch.Tensor)[0] == before[0][0]:
            problems.append("the end of the inner trace takes the reader out")
        torch.ones(1)._cdata
    if [inner.asked, outer.asked] != [[("Tensor", "_version")], [("Tensor", "_version"), ("Tensor", "_cdata")]]:
        problems.append(f"the inner trace has {inner.asked}, and the outer one {outer.asked}")
    compare("a trace in a trace")
    model = nn.Sequential(nn.Linear(WIDTH, WIDTH), nn.ReLU())
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        for _ in range(CALLS):
            model(torch.rand(4, WIDTH))
            ctx.flush()
        if ctx.replay_outcomes[ReplayOutcome.DONE] == 0:
            problems.append("the model does not replay")
    if [fields_of(cls)[0] for cls in CLASSES] != [slot for slot, _, _ in before]:
        problems.append("a class keeps another slot after a session")
    return problems


# The words from the start of the state of an interpreter of CPython 3.14 to the end of its table from a tag to a type.
STATE_WORDS = 223112 // 8


def judge_dead_class() -> list[str]:
    """Change a class in a trace, free it, and look for its address in the table of CPython from a tag to a type."""
    ctypes.pythonapi.PyInterpreterState_Get.restype = ctypes.c_void_p
    words = (ctypes.c_uint64 * STATE_WORDS).from_address(ctypes.pythonapi.PyInterpreterState_Get())
    problems = []
    for has_trace in (False, True):

        class Late(torch.Tensor):
            """A class of a program that ends."""

        Late.mark = 1
        torch.ones(1).as_subclass(Late).mark
        address, gone = id(Late), weakref.ref(Late)
        places = [place for place in range(STATE_WORDS) if words[place] == address]
        with Names() if has_trace else contextlib.nullcontext():
            Late.mark = 2
            # The class takes a third tag after the change, as a hot read of it does.
            ctypes.pythonapi.PyUnstable_Type_AssignVersionTag(ctypes.py_object(Late))
        del Late
        gc.collect()
        held = [place for place in range(STATE_WORDS) if words[place] == address]
        if len(places) != 1 or gone() is not None or held:
            problems.append(f"with a trace {has_trace}: the table holds the class at {places}, and after its end at "
                            f"{held}")
    return problems


def judge_hot_code() -> list[str]:
    """Change the class between two traces, and run the code that CPython specialized in the first one."""
    tensor = torch.ones(3)
    first = {"mark_of_test": property(lambda _self: 1), "__len__": torch.Tensor.__len__,
             "__bool__": torch.Tensor.__bool__, "__getitem__": torch.Tensor.__getitem__,
             "__setattr__": torch.Tensor.__setattr__}
    second = {"mark_of_test": property(lambda _self: 2), "__len__": lambda _self: 77, "__bool__": lambda _self: False,
              "__getitem__": lambda _self, _key: "item",
              "__setattr__": lambda self, name, _value: object.__setattr__(self, name, "written")}

    def read_all() -> list[Any]:
        """Run each operation on one line of its own."""
        found = []
        found.append(tensor.mark_of_test)
        found.append(len(tensor))
        found.append(bool(tensor[:1]) if type(tensor[:1]) is torch.Tensor else False)
        found.append(tensor[0] if isinstance(tensor[0], str) else float(tensor[0]))
        tensor.kept_of_test = "plain"
        found.append(tensor.kept_of_test)
        return found

    def give(names: dict[str, Any]) -> None:
        """Write the class."""
        for name, value in names.items():
            setattr(torch.Tensor, name, value)

    problems = []
    kept = {name: vars(torch.Tensor).get(name) for name in second}
    try:
        for turn in range(3):
            give(first)
            with Names():
                rows = [read_all() for _ in range(200)]
            rows += [read_all() for _ in range(200)]
            if any(row != [1, 3, True, 1.0, "plain"] for row in rows):
                problems.append(f"turn {turn}: the first state gives {rows[-1]}")
            give(second)
            rows = [read_all() for _ in range(200)]
            with Names():
                rows += [read_all() for _ in range(200)]
            if any(row != [2, 77, False, "item", "written"] for row in rows):
                problems.append(f"turn {turn}: the second state gives {rows[0]} and {rows[-1]}")
    finally:
        for name, value in kept.items():
            if value is None:
                delattr(torch.Tensor, name)
            else:
                setattr(torch.Tensor, name, value)
    return problems


def judge_change() -> list[str]:
    """Change the class in a trace, and look at a plan that reads the class, and at hot code."""

    class Reading(nn.Module):
        """A layer times an attribute of the class of a tensor."""

        def __init__(self) -> None:
            """Make the layer."""
            super().__init__()
            self.lin = nn.Linear(WIDTH, WIDTH)

        def forward(self, source: torch.Tensor) -> torch.Tensor:
            """Run the layer."""
            return self.lin(source) * torch.Tensor.scale_of_test

    problems = []
    tensor = torch.ones(1)
    torch.Tensor.scale_of_test = 2.0

    def read_scale() -> float:
        """Read the attribute in one place of the bytecode."""
        return tensor.scale_of_test

    try:
        model = Reading()
        with CrucibleNative() as ctx, torch.no_grad():
            ctx.enable_region_replay(model)
            for _ in range(CALLS):
                model(torch.rand(4, WIDTH))
                ctx.flush()
                read_scale()
            replays, stale = ctx.replay_outcomes[ReplayOutcome.DONE], ctx.replay_counts()["stale_calls"]
            first_tag = fields_of(torch.Tensor)[1]
            with Names():
                read_scale()
                torch.Tensor.scale_of_test = 3.0
            if fields_of(torch.Tensor)[1] == first_tag:
                problems.append("the first tag comes back after a change of the class")
            if read_scale() != 3.0:
                problems.append(f"hot code reads {read_scale()} after the change")
            source = torch.rand(4, WIDTH)
            if not torch.equal(model(source), model.lin(source) * 3.0):
                problems.append("the call after the change gives a wrong result")
            if replays == 0 or ctx.replay_counts()["stale_calls"] != stale + 1:
                problems.append(f"{replays} calls replay, and the change does not end the plan")
    finally:
        del torch.Tensor.scale_of_test
    return problems


def judge_threads() -> list[str]:
    """Read and trace in another thread while this thread traces."""
    problems, values, others = [], [], Names()
    before = warm_classes()
    started, ended = threading.Event(), threading.Event()

    def work() -> None:
        """Read alone, and then in a trace that ends after the one of the other thread."""
        values.append(torch.ones(1)._version)
        with others:
            values.append(torch.ones(1)._cdata != 0)
            started.set()
            ended.wait(30)
            values.append(torch.ones(1)._version)

    with Names() as names:
        thread = threading.Thread(target=work)
        thread.start()
        started.wait(30)
        torch.ones(1)._base
    ended.set()
    thread.join()
    if names.asked != [("Tensor", "_base")] or others.asked != [("Tensor", "_cdata"), ("Tensor", "_version")]:
        problems.append(f"this thread has {names.asked}, and the other one {others.asked}")
    if values != [0, True, 0] or not names.saw_each or not others.saw_each:
        problems.append(f"the values of the other thread are {values}")
    if [fields_of(cls) for cls in CLASSES] != before:
        problems.append("the fields of the classes differ after both traces")
    return problems


def judge_late_trace() -> list[str]:
    """Start a second trace after a forward made a class of tensors, in the same thread and in another one."""

    def trace_once() -> None:
        """Start and end a trace."""
        with Names():
            pass

    def trace_in_thread() -> None:
        """The same in another thread."""
        thread = threading.Thread(target=trace_once)
        thread.start()
        thread.join()

    problems = []
    for way, start in (("no other trace", lambda: None), ("the same thread", trace_once),
                       ("another thread", trace_in_thread)):
        with Names() as names:

            class Late(torch.Tensor):
                """A class of the forward."""

            late = torch.ones(1).as_subclass(Late)
            with torch._C.DisableTorchFunctionSubclass():
                late._version
            start()
        if names.asked or names.saw_each:
            problems.append(f"{way}: the names are {names.asked}, and the trace tells no miss")
        del Late, late
        gc.collect()
    return problems


CASES: dict[str, Callable[[], list[str]]] = {
    "names": judge_names,
    "ways out": judge_ways_out,
    "dead class": judge_dead_class,
    "hot code": judge_hot_code,
    "change": judge_change,
    "threads": judge_threads,
    "late trace": judge_late_trace,
}


def main(names: list[str]) -> int:
    """Run the named cases, or each case (run_cases)."""
    torch.set_num_threads(1)
    return run_cases("test_name_reader", CASES, names)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

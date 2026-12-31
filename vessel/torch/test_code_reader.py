#!/usr/bin/env python3
"""The reader of the bytecode gives what dis gives, and the pins read the same names from both.

code_reader.py decodes the bytes of a function itself, because dis takes most of the time of the
first plan of a process.  Here dis is the oracle.

    library      each function of torch, of numpy and of the loaded standard library
    prefixes     a function with more names, constants, locals and longer jumps than one byte
                 counts, up to two EXTENDED_ARG before one instruction
    tables       functions with try, with, match, async and generators, which have exception
                 tables and jumps back
    instrumented a function that ran often, so CPython wrote specialized opcodes into it, also
                 while a tool of sys.monitoring listens to each of its instructions
    reads        the names that the pins read from each function (reads_of) are the ones that a
                 reading with dis gives

Usage:
    python test_code_reader.py [CASE ...]

Exit 0 when each case passes, 1 otherwise.
"""

from __future__ import annotations

import dis
import itertools
import sys
import types
from collections.abc import Callable, Iterable, Iterator
from pathlib import Path
from typing import Any

import numpy  # noqa: F401  Its functions are a part of the case library
import torch

sys.path.insert(0, str(Path(__file__).resolve().parent))

import replay_pins
from case_runner import run_cases
from code_reader import instructions_of, operators_of, units_of
from replay_pins import Read, ReadKind, reads_of


def codes_in(code: types.CodeType) -> Iterator[types.CodeType]:
    """A code object and each one nested in it."""
    yield code
    for constant in code.co_consts:
        if isinstance(constant, types.CodeType):
            yield from codes_in(constant)


def codes_of_process() -> list[types.CodeType]:
    """The code of each function of Python in the loaded modules and in their classes, in the order of the files and the
    lines.  The garbage collector does not list them all, because the parent of a child can freeze them."""
    namespaces = [vars(module) for module in list(sys.modules.values()) if type(module) is types.ModuleType]
    owned = [vars(value) for names in namespaces for value in list(names.values()) if isinstance(value, type)]
    found: dict[types.CodeType, None] = {}
    for value in (value for names in (*namespaces, *owned) for value in list(names.values())):
        if isinstance(value, property):
            value = value.fget
        inner = getattr(value, "__func__", value) if isinstance(value, (classmethod, staticmethod)) else value
        if type(inner) is types.FunctionType:
            found.update(dict.fromkeys(codes_in(inner.__code__)))
    return sorted(found, key=lambda code: (code.co_filename, code.co_firstlineno, code.co_qualname, code.co_code))


def compile_code(source: str) -> list[types.CodeType]:
    """The code objects of the functions of a source."""
    return [inner for inner in codes_in(compile(source, "own_source.py", "exec")) if inner.co_name != "<module>"]


def compare_with_dis(codes: Iterable[types.CodeType]) -> list[str]:
    """Compare each instruction of some code objects with the one of dis, which names each prefix as an instruction too."""
    problems = []
    for code in codes:
        given = [one for one in dis.get_instructions(code) if one.opname != "EXTENDED_ARG"]
        mine = instructions_of(code)
        for one, other in itertools.zip_longest(mine, given):
            if one is None or other is None:
                problems.append(f"{code.co_qualname}: {len(mine)} instructions, and dis gives {len(given)}")
                break
            symbol = other.argrepr if other.opname == "BINARY_OP" else ""
            # dis gives the place of a jump and the function of a conversion, and the reader gives the argument for both.
            has_own_value = other.opcode in dis.hasjump or other.opname in ("END_ASYNC_FOR", "CONVERT_VALUE")
            is_same_value = has_own_value or one.argval is other.argval or (
                type(one.argval) is type(other.argval) and one.argval == other.argval)
            if (one.opcode, one.opname, one.arg, one.offset, one.symbol) != (
                    other.opcode, other.opname, other.arg, other.offset, symbol) or not is_same_value:
                problems.append(f"{code.co_qualname}: {one}, and dis gives {other}")
                break
        opcodes, arguments = units_of(code)
        symbols = {one.argrepr if one.opname == "BINARY_OP" else one.argval for one in given
                   if one.opname in ("BINARY_OP", "COMPARE_OP")}
        if len(opcodes) != len(arguments) or operators_of(opcodes, arguments) != symbols:
            problems.append(f"{code.co_qualname}: the operators {operators_of(opcodes, arguments)}, and dis gives {symbols}")
    return problems[:8]


def judge_library() -> list[str]:
    """Compare the functions of the process, which are some ten thousand."""
    codes = codes_of_process()
    problems = compare_with_dis(codes)
    if len(codes) < 10_000 or not any(code.co_filename.startswith(str(Path(torch.__file__).parent)) for code in codes):
        problems.append(f"the process holds {len(codes)} functions, so the case shows too little")
    return problems


def write_wide(count: int) -> str:
    """The source of functions with a count of names, of constants and of locals, and with a jump over all of them."""
    names = "\n".join(f"    x.name_{place}" for place in range(count))
    constants = "\n".join(f"    x({place}.5)" for place in range(count))
    values = "\n".join(f"    value_{place} = x" for place in range(count))
    return (f"def read_names(x):\n    while x:\n{names.replace('    x', '        x')}\n    return x.last\n"
            f"def read_constants(x):\n    if x:\n{constants.replace('    x', '        x')}\n    return -1.25\n"
            f"def write_locals(x):\n{values}\n    return value_{count - 1}, value_0\n")


def judge_prefixes() -> list[str]:
    """Compare functions whose arguments need one prefix and two of them."""
    problems = []
    for count, most in ((300, 1), (33_000, 2)):
        codes = compile_code(write_wide(count))
        problems += compare_with_dis(codes)
        row = bytes([dis.opmap["EXTENDED_ARG"]]) * most
        if not any(row in code.co_code[::2] for code in codes):
            problems.append(f"no function with {count} parts has a row of {most} prefixes, so the case shows nothing")
        names = {read.name for read in reads_of(codes[0]) if read.kind is ReadKind.ATTRIBUTE}
        if names != {f"name_{place}" for place in range(count)} | {"last"}:
            problems.append(f"the pins read {len(names)} names of {count + 1}")
    return problems


TABLES = '''
def guard(x):
    try:
        with x.lock as held:
            return held.value
    except (ValueError, x.errors) as error:
        raise RuntimeError(f"{error!r:>10}") from error
    finally:
        x.close()

def choose(x):
    match x:
        case Point(first=0, second=other):
            return other
        case Point(1, 2):
            return x.name
        case {"key": value, **rest}:
            return value, rest
        case [first, *others] if first != others:
            return first % 2
    return {**x.table, "more": 1} | x.other

async def wait(x):
    async with x.session as session:
        async for part in session.parts:
            yield await part
    return_value = [await one async for one in x.rows if one is not None]
    x.keep(return_value)

def generate(x):
    received = yield x.first
    yield from (part.inner for part in x.parts if part in received)
    del x.first, x[0]
    x.total += 1
    global counter
    counter = sorted(x, key=lambda one: -one.size)

class Child(Base):
    @property
    def size(self):
        return super().size + self.extra

    def show(self):
        return "%s and %d" % (self.name, self.size), f"{self.size:.3f}", self.name == "x"
'''


def judge_tables() -> list[str]:
    """Compare functions with exception tables, patterns, jumps back and async code."""
    codes = compile_code(TABLES)
    problems = compare_with_dis(codes)
    if not any(code.co_exceptiontable for code in codes):
        problems.append("no function has an exception table")
    return problems


class Holder:
    """An object whose attribute a loop reads, so CPython specializes the read."""

    size = 3

    def total(self, rows: list[int]) -> int:
        """A sum with reads, compares and calls."""
        found = 0
        for row in rows:
            if row != self.size:
                found += row * self.size - len(rows)
        return found


def judge_instrumented() -> list[str]:
    """Read a function before it runs, after many runs, while a tool hears each instruction, and after that."""
    code, holder, rows = Holder.total.__code__, Holder(), list(range(50))
    first, kept = instructions_of(code), code.co_code
    problems, monitoring, heard = [], sys.monitoring, []

    def look(when: str) -> None:
        """Compare the instructions with the first ones and with the ones of dis."""
        if instructions_of(code) != first or code.co_code != kept:
            problems.append(f"the instructions differ {when}")
        problems.extend(f"{when}: {problem}" for problem in compare_with_dis([code]))

    for _ in range(2000):
        holder.total(rows)
    look("after many runs")
    adaptive = [one.opname for one in dis.get_instructions(code, adaptive=True)]
    if adaptive == [one.opname for one in dis.get_instructions(code)]:
        problems.append("CPython specialized nothing, so the case shows nothing")
    events = monitoring.events
    monitoring.use_tool_id(monitoring.PROFILER_ID, "test of the reader")
    try:
        monitoring.register_callback(monitoring.PROFILER_ID, events.INSTRUCTION, lambda code, offset: heard.append(offset))
        monitoring.set_local_events(monitoring.PROFILER_ID, code, events.INSTRUCTION | events.LINE)
        holder.total(rows)
        look("while a tool listens")
    finally:
        monitoring.set_local_events(monitoring.PROFILER_ID, code, 0)
        monitoring.free_tool_id(monitoring.PROFILER_ID)
    look("after the tool")
    if not heard or not set(heard) <= {one.offset for one in first} | {
            one.offset for one in dis.get_instructions(code) if one.opname == "EXTENDED_ARG"}:
        problems.append(f"the tool heard {len(heard)} instructions at other places than the reader names")
    return problems


def is_self(code: types.CodeType, before: dis.Instruction | None) -> bool:
    """True when an instruction loads self in a method."""
    owner = code.co_qualname.rpartition(".")[0]
    return (before is not None and before.opname.startswith("LOAD_FAST") and before.argval == "self"
            and owner != "" and not owner.endswith("<locals>"))


def read_with_dis(code: types.CodeType) -> set[Read]:
    """The reads of a code object from the instructions of dis, one rule after the other."""
    names, facts = replay_pins, {ReadKind.VALUE: set(), ReadKind.FACT: set(), ReadKind.READER: set()}
    steps = [one for one in dis.get_instructions(code) if one.opname != "EXTENDED_ARG"]
    found = {Read(ReadKind.CELL, name) for name in code.co_freevars} | names._computed_reads(instructions_of(code))
    texts = [text for text in code.co_consts if isinstance(text, str)]
    for before, step, after in zip([None, *steps], steps, steps[1:]):
        if step.opcode not in dis.hasname or is_self(code, before):
            continue
        is_value = not step.arg & 1 and after.opname != "PUSH_NULL"
        if step.argval in names.TENSOR_FACTS and step.opname.endswith("_ATTR"):
            facts[ReadKind.FACT].add(step.argval)
        if is_value and (step.argval in names._HIDDEN_FUNCTIONS.get(step.opname, ()) or (
                step.argval in names.FACT_CALLS and before is not None and before.argval in names._FACT_OWNERS)):
            facts[ReadKind.VALUE].add(step.argval)
        if is_value and step.argval in names._READER_NAMES and step.opname == "LOAD_ATTR":
            facts[ReadKind.READER].add(step.argval)
    held = {step.argval for step in steps if step.opcode in dis.hasname}
    if held & names._C_READERS:
        facts[ReadKind.VALUE] |= set(texts) & (names.HOST_READS | names.FACT_CALLS)
    if held & names._NAME_READERS:
        facts[ReadKind.FACT] |= set(texts) & names.TENSOR_FACTS.keys()
        facts[ReadKind.READER] |= set(texts) & names._READER_NAMES
    found |= {Read(kind, name) for kind, told in facts.items() for name in told}
    for step in steps:
        if step.opcode in dis.hasname:
            kind = (ReadKind.GLOBAL if step.opname in names._GLOBAL_OPERATIONS
                    else ReadKind.IMPORT if step.opname == "IMPORT_NAME" else ReadKind.ATTRIBUTE)
            found.add(Read(kind, step.argval))
        if step.opname in ("FORMAT_SIMPLE", "FORMAT_WITH_SPEC", "CONVERT_VALUE", "CONTAINS_OP") or (
                step.opname == "COMPARE_OP" and step.argval in ("==", "!=")) or (
                step.opname == "BINARY_OP" and step.argrepr == "%"):
            found.add(Read(ReadKind.WHOLE, ""))
        if step.opname in ("DICT_MERGE", "DICT_UPDATE") or (step.opname == "BINARY_OP" and step.argrepr in ("|", "|=")):
            found.add(Read(ReadKind.ATTRIBUTE, "keys"))
    told = {read.name for read in found}
    patterns = [(before.argval, step.arg) for before, step in itertools.pairwise(steps) if step.opname == "MATCH_CLASS"]
    found |= {Read(ReadKind.ATTRIBUTE, name) for listed, _ in patterns for name in listed}
    if any(count for _, count in patterns) or names._NAMESPACE_METHODS & {*told, *texts}:
        found.add(Read(ReadKind.NAMESPACE, ""))
    if told & names._NAME_READERS:
        found |= {Read(ReadKind.ATTRIBUTE, part) for text in texts for part in (text, *text.split("."))}
        found |= {Read(ReadKind.NAMESPACE, "")} if "__dict__" in texts else set()
    if "globals" in told:
        found |= {Read(ReadKind.GLOBAL, text) for text in texts}
    if told & names._MODULE_READERS:
        found |= {Read(ReadKind.IMPORT, text) for text in texts if all(part.isidentifier() for part in text.split("."))}
    return found


def judge_reads() -> list[str]:
    """Compare the reads of the pins with the ones from dis, for each function of the process and for own ones."""
    codes = [*codes_of_process(), *compile_code(TABLES), *compile_code(write_wide(300))]
    problems, kinds = [], set()
    for code in codes:
        mine, given = set(reads_of(code)), read_with_dis(code)
        kinds |= {read.kind for read in given}
        if mine != given:
            problems.append(f"{code.co_qualname}: only the pins read {mine - given}, and only dis gives {given - mine}")
    missing = set(ReadKind) - kinds - {ReadKind.LOAD}
    if missing:
        problems.append(f"no function has a read of the kinds {missing}")
    return problems[:8]


CASES: dict[str, Callable[[], list[str]]] = {
    "library": judge_library,
    "prefixes": judge_prefixes,
    "tables": judge_tables,
    "instrumented": judge_instrumented,
    "reads": judge_reads,
}


def main(names: list[str]) -> int:
    """Run the named cases, or each one (run_cases)."""
    values: Any = names
    return run_cases("test_code_reader", CASES, values)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

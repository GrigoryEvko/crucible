"""The instructions of a code object, with the facts that the pins of a replay read and no other one.

dis.get_instructions also makes the text of each constant, the labels of the jumps, the lines and the positions.  The
first plan of a process reads some thousand functions, and there dis took most of the time.  So this file decodes the
bytes itself, with the tables of dis:

    unit        two bytes: the opcode and the low byte of its argument.  co_code holds the plain opcodes, also of a
                function that runs often or that a tool of sys.monitoring listens to
    cache       the units after an instruction in which CPython keeps what it learned.  In co_code each one has the
                opcode 0, which no instruction has
    prefix      EXTENDED_ARG gives the next instruction 8 more bits of its argument.  It is no instruction here
    argval      the name, the constant or the local that the argument stands for, as dis gives it.  The argument itself
                stands there for a jump, for the conversion of an f-string and for each opcode that no table names
"""

from __future__ import annotations

import dis
import itertools
import types
from typing import Any, NamedTuple

# The opcodes that co_code can hold.  The tables of dis also name the ones that only the compiler uses, past one byte.
_OPCODES = range(256)
_EXTENDED = dis.opmap["EXTENDED_ARG"]
_COMPARE = dis.opmap["COMPARE_OP"]
_SMALL_INT = dis.opmap["LOAD_SMALL_INT"]
_BINARY = dis.opmap["BINARY_OP"]
_HAS_ARGUMENT = frozenset(dis.hasarg)
_NAMES = tuple(dis.opname[:256])
# The bits of the argument of an instruction with a name that are no part of the place of the name.
_NAME_SHIFTS = {opcode: {"LOAD_GLOBAL": 1, "LOAD_ATTR": 1, "LOAD_SUPER_ATTR": 2}.get(dis.opname[opcode], 0)
                for opcode in dis.hasname if opcode in _OPCODES}
_CONSTANTS = frozenset(opcode for opcode in dis.hasconst if opcode in _OPCODES and opcode != _SMALL_INT)
_PAIRS = frozenset(dis.opmap[name] for name in ("LOAD_FAST_LOAD_FAST", "LOAD_FAST_BORROW_LOAD_FAST_BORROW",
                                                "STORE_FAST_LOAD_FAST", "STORE_FAST_STORE_FAST"))
_LOCALS = frozenset(opcode for opcode in (*dis.haslocal, *dis.hasfree) if opcode in _OPCODES) - _PAIRS
_SYMBOLS = tuple(symbol for _, symbol in dis._nb_ops)
# Makes one record of a class of NamedTuple from a tuple of its fields.  A call of the class runs a function of Python that
# does the same.  A walk of the pins makes some thousand records, and that function costs more than their content.
new_record = tuple.__new__


class Instruction(NamedTuple):
    """One instruction of a code object, in the words of dis.

    Attributes:
        opcode: The number of the operation
        opname: Its name
        arg: The argument with the bits of its prefixes, or None for an operation that takes none
        argval: What the argument stands for
        offset: The place of the instruction in the bytes, after its prefixes
    """

    opcode: int
    opname: str
    arg: int | None
    argval: Any
    offset: int

    @property
    def symbol(self) -> str:
        """The operator of a BINARY_OP, such as + or [], and an empty text for each other operation."""
        return _SYMBOLS[self.arg] if self.opcode == _BINARY else ""


def value_of(code: types.CodeType, opcode: int, arg: int) -> Any:
    """What the argument of an instruction stands for (Instruction.argval)."""
    shift = _NAME_SHIFTS.get(opcode)
    if shift is not None:
        return code.co_names[arg >> shift]
    if opcode in _LOCALS:
        return code._varname_from_oparg(arg)
    if opcode in _CONSTANTS:
        return code.co_consts[arg]
    if opcode in _PAIRS:
        return code._varname_from_oparg(arg >> 4), code._varname_from_oparg(arg & 15)
    return dis.cmp_op[arg >> 5] if opcode == _COMPARE else arg


def units_of(code: types.CodeType) -> tuple[bytes, list[int] | bytes]:
    """The opcodes of a code object and their arguments, with no cache and with each prefix in the argument after it.  An
    operation that takes no argument has the byte that stands there.  Linear in the bytes."""
    whole = code.co_code
    opcodes, low = whole[::2], whole[1::2]
    arguments = bytes(itertools.compress(low, opcodes))
    opcodes = opcodes.replace(b"\0", b"")
    if _EXTENDED not in opcodes:
        return opcodes, arguments
    kept, wide, high = bytearray(), [], 0
    for opcode, arg in zip(opcodes, arguments, strict=True):
        if opcode == _EXTENDED:
            high = (high | arg) << 8
        else:
            kept.append(opcode)
            wide.append(high | arg)
            high = 0
    return bytes(kept), wide


def operators_of(opcodes: bytes, arguments: list[int] | bytes) -> set[str]:
    """The symbol of each compare and of each binary operation among the units of a code object (units_of), such as ==
    and %.  Linear in the units."""
    found: set[str] = set()
    if _COMPARE in opcodes:
        found.update(dis.cmp_op[arg >> 5] for opcode, arg in zip(opcodes, arguments, strict=True) if opcode == _COMPARE)
    if _BINARY in opcodes:
        found.update(_SYMBOLS[arg] for opcode, arg in zip(opcodes, arguments, strict=True) if opcode == _BINARY)
    return found


def instructions_of(code: types.CodeType) -> list[Instruction]:
    """Each instruction of a code object, in order.  Linear in the bytes."""
    opcodes, arguments = units_of(code)
    whole = code.co_code[::2]
    offsets = [2 * place for place, opcode in enumerate(whole) if opcode not in (0, _EXTENDED)]
    return [new_record(Instruction, (opcode, _NAMES[opcode], arg, value_of(code, opcode, arg), offset)
                       if opcode in _HAS_ARGUMENT else (opcode, _NAMES[opcode], None, None, offset))
            for opcode, arg, offset in zip(opcodes, arguments, offsets, strict=True)]

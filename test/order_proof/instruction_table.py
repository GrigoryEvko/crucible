"""Write the table of the instructions of a library of kernels, which the model form of the check of the order reads.

usage: instruction_table.py SOURCE_ROOT LIBRARY TABLE
       instruction_table.py SOURCE_ROOT --self-test

The prover (prove_order.cpp) steps a kernel in the model of x86-64, and it judges each instruction before the step.
The model gives the effect of an instruction, but not its name.  So this script reads the disassembly of the library,
gives each instruction its class, and writes the parts that the judgement reads.

Classes
    MOVE     copies or moves whole lanes
    LOGIC    a bitwise operation
    FLOAT    a float operation, whose function of the model the recorder holds
    COMPARE  CMP, which can be the test of a NaN
    LANES    an integer compare of lanes, which can be the test of a NaN
    BIAS     an integer step before such a compare: a bias of the sign bit, or a minimum
    OTHER    an integer or control instruction.  No operand can hold a number of a term
    UNKNOWN  a name that no set of this file holds.  The prover refuses a kernel that reaches one
    A new name goes into its set only after a read of what the instruction does with its bits.

Table
    The first line gives the format, the count of the instructions and the end of the last offset.  Then each loaded
    segment has a line, and so does each entry of ENTRIES that the library exports:
        @segment BEGIN END ACCESS     ACCESS is 0 for a segment that is read-only, 1 for a writable one, 2 for code
        @entry NUMBER OFFSET          NUMBER is the place of the name in ENTRIES
    Each other line is one instruction, in the order of the offsets, with hexadecimal fields and one space between two
    fields:
        OFFSET CLASS MARKS CONDITION WRITTEN WRITTEN_BYTES PREDICATE LEFT RIGHT IMMEDIATE READS ADDRESSES CONTROL TEXT
    MARKS          the sum of the marks of MARK
    CONDITION      the condition of a jump, a set or a conditional move (CONDITION)
    WRITTEN        the general register that the first operand writes, or ff
    WRITTEN_BYTES  the mask of the bytes of it that the instruction writes
    PREDICATE      the predicate of a compare of lanes, or the operation of a bias (PREDICATE)
    LEFT, RIGHT    the two operands of a compare (operand_code)
    READS          the registers that the instruction reads, with a comma between two, or -
    ADDRESSES      the registers of its memory operand
    CONTROL        the registers that pick the lanes of a blend
    TEXT           the text of the disassembler, to the end of the line

Exit status: 0 on success, 1 when the disassembly cannot be read or the self-test fails, 2 on a usage error.
Complexity: linear in the instructions of the library.
"""

from __future__ import annotations

import sys
from dataclasses import dataclass
from pathlib import Path
from typing import TYPE_CHECKING

if TYPE_CHECKING:
    from assay.readers import objdump

FORMAT = "order-instructions"
VERSION = "1"
SELF_TEST_FLAG = "--self-test"
# The longest text of an instruction in the table.  The reader of the prover holds a line of 512 characters.
TEXT_LIMIT = 160

CLASS = {"MOVE": 0, "LOGIC": 1, "FLOAT": 2, "COMPARE": 3, "LANES": 4, "BIAS": 5, "OTHER": 6, "UNKNOWN": 7}
MARK = {
    # A load of one or two bytes into a general register.
    "NARROW_LOAD": 1,
    # A store of the low one or two bytes of a general register.
    "NARROW_STORE": 2,
    # An OR of a byte of the stack with zero, the probe of a new page.
    "STACK_PROBE": 4,
    # Two equal operands, so the result depends on no operand.
    "ZERO_IDIOM": 8,
    "WRITES_FLAGS": 16,
    # The elements are 64 bits wide.
    "WIDE": 32,
}
# After a compare of a magnitude with infinity, ABOVE is true for a NaN on the left, and BELOW for one on the right.
CONDITION = {"NONE": 0, "ABOVE": 1, "BELOW": 2, "OTHER": 3}
PREDICATE = {"NONE": 0, "EQUAL": 1, "ABOVE": 2, "BELOW": 3, "SUBTRACT": 4, "ADD": 5, "MINIMUM": 6}
NO_REGISTER = 0xFF
# The entries of a library of kernels and of a library of controls (kernel_call.h and controls.h).
ENTRIES = ("order_run_float", "order_run_double", "order_run_control")

MOVES = frozenset(
    "mov movabs movd movq movss movsd movaps movups movapd movupd movdqa movdqu movlps movhps movlpd movhpd movlhps "
    "movhlps movddup movshdup movsldup shufps shufpd unpcklps unpckhps unpcklpd unpckhpd punpckldq punpckhdq "
    "punpcklqdq punpckhqdq insertps extractps pshufd palignr pinsrd pinsrq pextrd pextrq psrldq pslldq blendps blendpd "
    "blendvps blendvpd pblendvb pblendw push pop xchg stos lddqu movntps vmovdqa32 vmovdqa64 vmovdqu8 vmovdqu16 "
    "vmovdqu32 vmovdqu64 vbroadcastss vbroadcastsd vbroadcastf128 vbroadcastf32x4 vbroadcastf64x2 vbroadcastf64x4 "
    "vbroadcastf32x8 vbroadcasti32x4 vbroadcasti64x4 vpbroadcastd vpbroadcastq vinsertf128 vextractf128 vinserti128 "
    "vextracti128 vperm2f128 vperm2i128 vpermd vpermq vpermps vpermpd vpermilps vpermilpd vpermt2ps vpermt2pd vpermt2d "
    "vpermt2q vpermi2ps vpermi2pd vpermi2d vpermi2q vshuff32x4 vshuff64x2 vshufi32x4 vshufi64x2 valignd valignq "
    "vinsertf32x4 vinsertf64x2 vinsertf32x8 vinsertf64x4 vinserti32x4 vinserti64x2 vinserti32x8 vinserti64x4 "
    "vextractf32x4 vextractf64x2 vextractf32x8 vextractf64x4 vextracti32x4 vextracti64x2 vextracti32x8 vextracti64x4 "
    "vblendmps vblendmpd vpblendmd vpblendmq vpblendd vmaskmovps vmaskmovpd vpmaskmovd vpmaskmovq vexpandps vexpandpd "
    "vcompressps vcompresspd vgatherdps vgatherqps vgatherdpd vgatherqpd vscatterdps vscatterqps vscatterdpd "
    "vscatterqpd".split()
)
LOGIC = frozenset(
    "and or xor btr andps andpd andnps andnpd orps orpd xorps xorpd pand pandn por pxor vpandd vpandq vpandnd vpandnq "
    "vpord vporq vpxord vpxorq vpternlogd vpternlogq".split()
)
FLOATS = frozenset(
    "addps addpd addss addsd subps subpd subss subsd mulps mulpd mulss mulsd divps divpd divss divsd haddps haddpd "
    "sqrtps sqrtpd sqrtss sqrtsd maxps maxpd maxss maxsd minps minpd minss minsd ucomiss ucomisd comiss comisd cvtss2sd "
    "cvtsd2ss cvtps2pd cvtpd2ps rcpps rcpss rsqrtps rsqrtss vrcp14ps vrcp14ss vrcp14pd vrsqrt14ps vrsqrt14ss "
    "vrsqrt14pd vdpbf16ps".split()
)
BIASES = {
    "psubd": "SUBTRACT",
    "psubq": "SUBTRACT",
    "paddd": "ADD",
    "paddq": "ADD",
    "pminud": "MINIMUM",
    "pminuq": "MINIMUM",
}
OTHERS = frozenset(
    "add sub test inc dec neg not shl shr sar shlx shrx sarx imul lea movzx movsx movsxd lzcnt tzcnt popcnt bsr bsf bt "
    "bts adc sbb andn jmp call ret leave nop endbr64 ud2 vzeroupper ldmxcsr stmxcsr rorx bzhi blsr blsi blsmsk bextr "
    "shld shrd cld pause prefetcht0 prefetcht1 prefetcht2 ptest pslld psllq psrld psrlq psrad pmaxud pminsd pmaxsd "
    "pmulld vpmullq vpmaxuq vpsllvd vpsllvq vpsrlvd vpsrlvq vptestmd vptestmq vptestnmd vptestnmq pmovsxdq pmovzxdq "
    "vpmovm2d vpmovm2q vpmovd2m vpmovq2m vpbroadcastb vpbroadcastw pshufb".split()
)
# These also read RAX and RDX.
IMPLICIT = frozenset("mul div idiv cdq cqo cdqe cwde cmpxchg xadd".split())
KEEPS_FLAGS = frozenset(
    "not shlx shrx sarx rorx lea movzx movsx movsxd jmp call ret leave nop endbr64 ud2 vzeroupper ldmxcsr stmxcsr "
    "prefetcht0 prefetcht1 prefetcht2 cdq cqo cdqe cwde pause cld".split()
)
# The first operand is only written.  BSR and BSF of zero leave their target as it was.  A number in it then stays a
# number, and a later integer use of it is refused.
WRITES_FIRST = frozenset(
    "bsr bsf mov movabs movd movq pop lea movzx movsx movsxd lzcnt tzcnt popcnt shlx shrx sarx rorx andn bzhi blsr blsi "
    "blsmsk bextr stmxcsr".split()
)
# The names of a VEX or an EVEX form that read their first operand.
READS_FIRST = (
    "vfmadd",
    "vfmsub",
    "vfnmadd",
    "vfnmsub",
    "vpermi2",
    "vpermt2",
    "vpternlog",
    "vptest",
    "vdpbf16",
    "vucomis",
    "vcomis",
)
KEEPS_FIRST = frozenset("cmp test push bt jmp call ud2 mul div idiv".split())
FUSED = ("vfmadd", "vfmsub", "vfnmadd", "vfnmsub")
LEGACY = ("ax", "cx", "dx", "bx", "sp", "bp", "si", "di")
SCALAR_LOGIC = frozenset({"and", "or", "xor", "btr"})


@dataclass(frozen=True, slots=True)
class Register:
    """A data register: its number, the count of its 32-bit words, and the bytes of a general register."""

    is_vector: bool
    number: int
    words: int
    bytes: int

    def code(self) -> int:
        """Return the register as one number: the four parts, from the highest byte."""
        return int(self.is_vector) << 24 | self.number << 16 | self.words << 8 | self.bytes


def register_table() -> dict[str, Register]:
    """Return the general registers and the vector registers by their names."""
    table: dict[str, Register] = {}
    for number in range(16):
        old = LEGACY[number] if number < 8 else ""
        table[f"r{old}" if old else f"r{number}"] = Register(False, number, 2, 0xFF)
        table[f"e{old}" if old else f"r{number}d"] = Register(False, number, 1, 0x0F)
        table[old or f"r{number}w"] = Register(False, number, 1, 0x03)
        if number < 4:
            table[f"{old[0]}l"] = Register(False, number, 1, 0x01)
            table[f"{old[0]}h"] = Register(False, number, 1, 0x02)
        else:
            table[f"{old}l" if old else f"r{number}b"] = Register(False, number, 1, 0x01)
    for number in range(32):
        for letter, words in (("x", 4), ("y", 8), ("z", 16)):
            table[f"{letter}mm{number}"] = Register(True, number, words, 0)
    return table


REGISTERS = register_table()


def plain(name: str) -> str:
    """Return a name without the V of a VEX or an EVEX form."""
    return name.removeprefix("v")


def holds(names: frozenset[str], name: str) -> bool:
    """Tell whether a set holds a name, or the name of its form with no VEX prefix."""
    return name in names or plain(name) in names


def is_float_compare(name: str) -> bool:
    """Tell whether a name is a compare of floats, such as CMPUNORDPS.  CMPS is the compare of two strings."""
    return plain(name).startswith("cmp") and len(plain(name)) > 5 and name.endswith(("ps", "pd", "ss", "sd"))


def condition_of(name: str) -> str:
    """Return the condition that a jump, a set or a conditional move reads, or no text.  ADC and SBB read the carry."""
    if name in ("adc", "sbb"):
        return "b"
    if name.startswith("set") or (name.startswith("j") and name != "jmp"):
        return name.removeprefix("set") if name.startswith("set") else name[1:]
    return name[4:] if name.startswith("cmov") else ""


def class_of(name: str) -> str:
    """Return the class of an instruction by its name (the classes)."""
    is_mask = name.startswith("k")
    if name == "cmp":
        return "COMPARE"
    if plain(name) in BIASES:
        return "BIAS"
    if name.startswith(("vpcmp", "pcmpgt", "pcmpeq")):
        return "LANES"
    if holds(FLOATS, name) or is_float_compare(name) or name.startswith(FUSED):
        return "FLOAT"
    if holds(LOGIC, name):
        return "LOGIC"
    if holds(MOVES, name) or name.startswith("cmov"):
        return "MOVE"
    if holds(OTHERS, name) or name in IMPLICIT or is_mask or condition_of(name):
        return "OTHER"
    return "UNKNOWN"


def predicate_of(name: str, kind: str) -> str:
    """Return the predicate of a compare of lanes of 32 or 64 bits, or the operation of a bias, or NONE."""
    if kind == "BIAS":
        return BIASES[plain(name)]
    if kind != "LANES" or not name.endswith(("d", "q")):
        return "NONE"
    text = name[name.index("cmp") + 3 : -1].removesuffix("u")
    if text in ("eq", "neq"):
        return "EQUAL"
    if text in ("gt", "le", "nle"):
        return "ABOVE"
    return "BELOW" if text in ("lt", "nlt") else "NONE"


def writes_flags(name: str, kind: str) -> bool:
    """Tell whether an instruction writes the flags that a later condition reads."""
    if kind == "COMPARE" or name in SCALAR_LOGIC:
        return True
    if plain(name) in ("ptest", "ucomiss", "ucomisd", "comiss", "comisd") or name.startswith(("kortest", "ktest")):
        return True
    is_scalar_integer = kind == "OTHER" and name[0] not in "vpk" and not condition_of(name)
    return (is_scalar_integer and name not in KEEPS_FLAGS) or name in ("popcnt", "adc", "sbb")


def register_of(operand: objdump.Operand) -> Register | None:
    """Return the data register of an operand, or None for each other operand."""
    from assay.readers import objdump

    return REGISTERS.get(operand.name) if isinstance(operand, objdump.Register) else None


def operand_code(operand: objdump.Operand) -> int:
    """Return an operand of a compare: 1 and the code of a register, 2 for memory, 3 for a number, or 0."""
    from assay.readers import objdump

    register = register_of(operand)
    if register is not None:
        return 1 << 32 | register.code()
    if isinstance(operand, objdump.Memory):
        return 2 << 32
    return 3 << 32 if isinstance(operand, objdump.Immediate) else 0


def is_only_written(name: str, operand: objdump.Operand, count: int) -> bool:
    """Tell whether the instruction only writes its first operand, a register."""
    from assay.readers import objdump

    if isinstance(operand, objdump.Register) and operand.mask is not None and not operand.zeroing:
        return False
    is_vector_form = name.startswith("v") and not name.startswith(READS_FIRST)
    return is_vector_form or name in WRITES_FIRST or name.startswith("set") or (name == "imul" and count == 3)


@dataclass(frozen=True, slots=True)
class Parts:
    """The registers that an instruction reads, the registers of its address, and the control of its blend."""

    reads: tuple[Register, ...]
    addresses: tuple[Register, ...]
    control: tuple[Register, ...]


def parts_of(name: str, operands: tuple[objdump.Operand, ...]) -> Parts:
    """Return the registers of an instruction by their use."""
    from assay.readers import objdump

    reads: list[Register] = []
    addresses: list[Register] = []
    for place, operand in enumerate(operands):
        if isinstance(operand, objdump.Memory):
            addresses += [REGISTERS[item] for item in operand.registers() if item in REGISTERS]
        register = register_of(operand)
        if register is not None and not (place == 0 and is_only_written(name, operand, len(operands))):
            reads.append(register)
    if name in IMPLICIT or name == "stos":
        reads += [REGISTERS["rax"], REGISTERS["rdx"]]
    control: list[Register] = []
    if plain(name).startswith(("blendv", "pblendv", "maskmov", "pmaskmov")):
        # The legacy forms of a blend take XMM0, and the disassembler does not always name it.
        named = register_of(operands[1 if "maskmov" in name else -1])
        control = ([named] if named is not None else []) + ([REGISTERS["xmm0"]] if name[0] != "v" else [])
    return Parts(tuple(reads), tuple(addresses), tuple(control))


def marks_of(name: str, kind: str, operands: tuple[objdump.Operand, ...]) -> int:
    """Return the sum of the marks of an instruction."""
    from assay.readers import objdump

    marks = MARK["WRITES_FLAGS"] if writes_flags(name, kind) else 0
    if name.endswith("q"):
        marks |= MARK["WIDE"]
    if (
        len(operands) == 2
        and register_of(operands[0]) is not None
        and name in ("mov", "movzx")
        and isinstance(operands[1], objdump.Memory)
        and operands[1].size in ("BYTE", "WORD")
    ):
        marks |= MARK["NARROW_LOAD"]
    if name == "mov" and isinstance(operands[0], objdump.Memory):
        source = register_of(operands[1])
        if source is not None and source.bytes in (0x01, 0x03):
            marks |= MARK["NARROW_STORE"]
    if (
        name == "or"
        and isinstance(operands[0], objdump.Memory)
        and operands[0].base == "rsp"
        and isinstance(operands[1], objdump.Immediate)
        and operands[1].value == 0
    ):
        marks |= MARK["STACK_PROBE"]
    is_same = len(operands) >= 2 and register_of(operands[-1]) is not None and operands[-1] == operands[-2]
    if is_same and ("xor" in name or name == "sub" or plain(name).startswith(("psub", "pcmpeq"))):
        marks |= MARK["ZERO_IDIOM"]
    return marks


def written_of(name: str, operands: tuple[objdump.Operand, ...]) -> tuple[int, int]:
    """Return the general register that the first operand writes, and the mask of its written bytes."""
    register = register_of(operands[0]) if operands else None
    if register is None or register.is_vector or name in KEEPS_FIRST or name == "nop":
        return NO_REGISTER, 0
    # A write of 32 bits clears the upper half.
    return register.number, 0xFF if register.bytes == 0x0F else register.bytes


def row_of(instruction: objdump.Instruction) -> str:
    """Return the line of one instruction (the table)."""
    from assay.readers import objdump

    name = instruction.mnemonic
    # The operand of a long NOP is no access.
    operands = () if name == "nop" else instruction.operands
    kind = class_of(name)
    condition = condition_of(name)
    is_compare = kind in ("COMPARE", "LANES", "BIAS") and len(operands) >= 2
    parts = parts_of(name, operands)
    immediate = (
        next((item.value for item in operands[-2:] if isinstance(item, objdump.Immediate)), 0)
        if kind == "COMPARE"
        else 0
    )
    side = {"a": "ABOVE", "be": "ABOVE", "b": "BELOW", "ae": "BELOW", "": "NONE"}.get(condition, "OTHER")
    written, written_bytes = written_of(name, operands)

    def codes(registers: tuple[Register, ...]) -> str:
        """Return the codes of some registers, with a comma between two."""
        return ",".join(f"{register.code():x}" for register in registers) or "-"

    numbers = (
        instruction.offset,
        CLASS[kind],
        marks_of(name, kind, operands),
        CONDITION[side],
        written,
        written_bytes,
        PREDICATE[predicate_of(name, kind)],
        operand_code(operands[-2]) if is_compare else 0,
        operand_code(operands[-1]) if is_compare else 0,
        immediate & 0xFFFFFFFFFFFFFFFF,
    )
    text = " ".join((*instruction.prefixes, name, instruction.operand_spelling()))[:TEXT_LIMIT].rstrip()
    return " ".join(
        (*(f"{number:x}" for number in numbers), codes(parts.reads), codes(parts.addresses), codes(parts.control), text)
    )


def table_of(functions: tuple[objdump.Function, ...], layout: tuple[str, ...]) -> str:
    """Return the table of the instructions of some functions, with the lines of the segments and the entries."""
    by_offset = {item.offset: item for function in functions for item in function.instructions}
    rows = [row_of(by_offset[offset]) for offset in sorted(by_offset)]
    end = max(by_offset, default=0) + 1
    return "\n".join((f"{FORMAT} {VERSION} {len(rows):x} {end:x}", *layout, *rows)) + "\n"


def layout_of(library: Path) -> tuple[str, ...]:
    """Return the lines of the loaded segments and of the entries of a library (the table).

    Raises:
        ElfError: If the library is no ELF file
    """
    from assay.readers import elf

    with elf.mapped(library) as member:
        loaded = [item for item in member.segments() if item.kind == elf.PT_LOAD]
        offsets = {item.name: item.value for item in member.dynamic_symbols() if item.value != 0}
    lines = []
    for segment in loaded:
        access = 2 if segment.flags & elf.PF_X else 1 if segment.flags & elf.PF_W else 0
        lines.append(f"@segment {segment.address:x} {segment.address + segment.memory_size:x} {access}")
    lines += [f"@entry {number:x} {offsets[name]:x}" for number, name in enumerate(ENTRIES) if name in offsets]
    return tuple(lines)


# The lines of the self-test: an instruction, and the parts of its row that the judgement reads.
CASES: tuple[tuple[str, dict[str, str]], ...] = (
    ("vaddps ymm0,ymm1,YMMWORD PTR [rdi+rax*4]", {"CLASS": "2", "READS": "1010800", "ADDRESSES": "702ff,2ff"}),
    ("vfmadd231ps zmm0,zmm1,zmm2", {"CLASS": "2", "READS": "1001000,1011000,1021000"}),
    ("vfrobps xmm0,xmm1,xmm2", {"CLASS": "7"}),
    (
        "cmp eax,0x7f800000",
        {"CLASS": "3", "LEFT": "10000010f", "RIGHT": "300000000", "IMMEDIATE": "7f800000", "MARKS": "10"},
    ),
    ("ja 1234", {"CLASS": "6", "CONDITION": "1"}),
    ("setb al", {"CONDITION": "2", "WRITTEN": "0", "WRITTEN_BYTES": "1"}),
    ("jp 1234", {"CONDITION": "3"}),
    ("vpcmpnleud k1,zmm0,zmm1", {"CLASS": "4", "PREDICATE": "2", "LEFT": "101001000", "MARKS": "0"}),
    ("vpcmpgtq ymm0,ymm1,ymm2", {"CLASS": "4", "PREDICATE": "2", "MARKS": "20"}),
    ("pcmpeqb xmm0,xmm1", {"CLASS": "4", "PREDICATE": "0"}),
    ("pminud xmm0,xmm1", {"CLASS": "5", "PREDICATE": "6"}),
    ("mov al,BYTE PTR [rsi]", {"CLASS": "0", "MARKS": "1", "WRITTEN_BYTES": "1", "ADDRESSES": "602ff"}),
    ("mov BYTE PTR [rdi],al", {"MARKS": "2", "READS": "101", "WRITTEN": "ff"}),
    ("mov eax,DWORD PTR [rsi]", {"MARKS": "0", "WRITTEN_BYTES": "ff", "READS": "-"}),
    ("or BYTE PTR [rsp],0x0", {"CLASS": "1", "MARKS": "14"}),
    ("vxorps xmm0,xmm0,xmm0", {"CLASS": "1", "MARKS": "8"}),
    ("vblendvps ymm0,ymm1,ymm2,ymm3", {"CONTROL": "1030800"}),
    ("blendvps xmm1,xmm2", {"CONTROL": "1020400,1000400"}),
    ("vmaskmovps YMMWORD PTR [rdi],ymm4,ymm5", {"CONTROL": "1040800"}),
    ("vpermt2ps zmm0,zmm1,zmm2", {"CLASS": "0", "READS": "1001000,1011000,1021000"}),
    ("vmovaps zmm0{k1},zmm1", {"READS": "1001000,1011000"}),
    ("vmovaps zmm0{k1}{z},zmm1", {"READS": "1011000"}),
    ("nop DWORD PTR [rax+rax*1+0x0]", {"CLASS": "6", "ADDRESSES": "-"}),
    ("bsr rax,rcx", {"READS": "102ff", "WRITTEN": "0"}),
)
FIELDS = (
    "OFFSET",
    "CLASS",
    "MARKS",
    "CONDITION",
    "WRITTEN",
    "WRITTEN_BYTES",
    "PREDICATE",
    "LEFT",
    "RIGHT",
    "IMMEDIATE",
    "READS",
    "ADDRESSES",
    "CONTROL",
)


def self_test() -> int:
    """Read the lines of CASES as a disassembly, and compare the named fields of their rows."""
    from assay.readers import objdump

    lines = [f"  {place:x}:\t{text}" for place, (text, _) in enumerate(CASES)]
    disassembly = "\n".join(("Disassembly of section .text:", "", "0000000000000000 <kernel>:", *lines))
    rows = table_of(objdump.parse(disassembly, "the self-test"), ()).splitlines()
    failures = 0
    if rows[0] != f"{FORMAT} {VERSION} {len(CASES):x} {len(CASES):x}":
        failures += 1
        print(f"instruction_table: the head is {rows[0]!r}", file=sys.stderr)
    for row, (text, wanted) in zip(rows[1:], CASES, strict=True):
        found = dict(zip(FIELDS, row.split(" "), strict=False))
        for field, value in wanted.items():
            if found[field] != value:
                failures += 1
                print(f"instruction_table: {text}: {field} is {found[field]}, and it must be {value}", file=sys.stderr)
    print(f"instruction_table: {len(CASES)} instructions, {failures} wrong field(s)")
    return 1 if failures else 0


def main(arguments: list[str]) -> int:
    """Write the table of a library, or do the self-test.

    Args:
        arguments: The words after the name of the script

    Returns:
        The exit status (the docstring of the module)
    """
    if len(arguments) != (2 if SELF_TEST_FLAG in arguments else 3):
        print("\n".join((__doc__ or "").splitlines()[2:4]), file=sys.stderr)
        return 2
    sys.path.insert(0, str(Path(arguments[0]).resolve() / "utils"))
    if arguments[1] == SELF_TEST_FLAG:
        return self_test()
    from assay.readers import elf, objdump

    library = Path(arguments[1])
    try:
        table = table_of(objdump.functions(library), layout_of(library))
    except (objdump.ObjdumpError, elf.ElfError) as problem:
        print(f"instruction_table: {problem}", file=sys.stderr)
        return 1
    Path(arguments[2]).write_text(table, encoding="utf-8")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

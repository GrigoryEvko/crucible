"""Check that no function of the base libraries reads a flag that an instruction leaves undefined.

usage: check_undefined_flags.py BUILD_DIR SOURCE_ROOT

Claim
    The manuals of Intel and AMD leave some flags undefined after some
    instructions, such as the sign flag after a multiply, or each flag after
    a division.  A processor then gives the flag a value of its own, and a
    branch on it can differ from one processor to the next.  An asm statement
    or a defect of the compiler can hold such a read, and a test on one
    processor cannot show it.  So no function of the base libraries reads a
    flag of CF, PF, AF, ZF, SF and OF that is undefined on a path to the read.

Scope
    The walk works inside one function only.  At the entry of a function, and
    after each call, each flag is undefined, because the ABI of x86-64 gives
    no flag across a call.  So the check refuses a function that reads a flag
    of its caller or of its callee, and it does not look at the instruction
    that set the flag there.  A place that no walk reaches, such as the target
    of a jump table, starts with each flag undefined too.  The hot part and
    the cold part of a function are one function.

    A call of a function that cannot return ends its path.  GCC puts a block
    with other predecessors right after such a call, and the block can read
    the flags of those predecessors.  The check finds the functions that
    cannot return in the code, and not in a list of names: such a function has
    no return and no jump out of it.  An indirect jump with the prefix notrack
    goes to a case of a switch of the same function, because each unit of the
    tree compiles with -fcf-protection=full.  Each other indirect jump counts
    as a jump out of the function.

    An instruction that the tables below do not name keeps each flag, so a
    new instruction that writes flags needs a row.

Levels
    The bytes of TZCNT and LZCNT run as BSF and BSR on a processor with no
    BMI1 and no LZCNT.  The two pairs give CF and ZF different meanings, and
    GCC emits TZCNT below x86-64-v3 for a source that is not zero.  So in an
    object below x86-64-v3 each flag is undefined after them.  The level of an
    object comes from its own compile command.

Objects
    The compile database of the build names each object.  The check reads the
    objects of the targets of LIBRARIES: the base libraries at the level of
    the build, and the level probe, which holds units of the base at x86-64.
    An object that is not there is a problem.

Control
    The check assembles test/shape/undefined_flags.s with the compiler of the
    build, and it reads that object as the objects of the libraries.  The
    findings must be the rows of CONTROL, at a level below x86-64-v3 and at a
    level from it on, so a walk that finds nothing cannot pass.

Verdict
    Exit 0 when the claim holds, with the counts of what the check read.  Exit
    1 for a finding, for an object that does not read, or for a control with
    other findings, and 2 on a usage error.  Complexity: one disassembly for
    each object, and for each function a pass for each change of a set of six
    flags.
"""

from __future__ import annotations

import argparse
import subprocess
import sys
import tempfile
from collections.abc import Sequence
from concurrent.futures import ProcessPoolExecutor
from dataclasses import dataclass
from pathlib import Path

CONTROL_SOURCE = "test/shape/undefined_flags.s"
LIBRARIES = ("foundation", "foundation_memory", "fixy", "crucible_level")
# The words of a compile command that give a level below x86-64-v3, and the word that gives BMI1 to such a level.
MARCH = "-march="
BELOW_V3 = ("-march=x86-64", "-march=x86-64-v2")
BMI1 = "-mbmi"
WORKERS = 8
# The most findings that a refusal prints.
MOST_NAMED = 20

# The flags are the letters C, P, A, Z, S and O of CF, PF, AF, ZF, SF and OF.
ALL = frozenset("CPAZSO")
NONE = frozenset("")

type Flags = frozenset[str]
# The flags that an instruction writes with a stated value, and the flags that it leaves undefined.
type Effect = tuple[Flags, Flags]

KEEPS: Effect = (NONE, NONE)
WRITES_ALL: Effect = (ALL, NONE)
LEAVES_ALL: Effect = (NONE, ALL)


def effects_by_mnemonic() -> dict[str, Effect]:
    """Return the effect of each mnemonic whose effect has no operand and no level in it (the claim)."""
    rows: tuple[tuple[str, str, str], ...] = (
        ("add sub cmp neg adc sbb cmpxchg xadd popcnt cmps scas popf popfq rdrand rdseed tpause umwait", "CPAZSO", ""),
        ("ptest vptest vtestps vtestpd pcmpistri pcmpistrm pcmpestri pcmpestrm", "CPAZSO", ""),
        ("vpcmpistri vpcmpistrm vpcmpestri vpcmpestrm fcomi fcomip fucomi fucomip", "CPAZSO", ""),
        ("comiss comisd ucomiss ucomisd vcomiss vcomisd vcomish vucomiss vucomisd vucomish", "CPAZSO", ""),
        ("kortestb kortestw kortestd kortestq ktestb ktestw ktestd ktestq", "CPAZSO", ""),
        ("inc dec", "PAZSO", ""),
        ("and or xor test", "CPZSO", "A"),
        ("imul mul", "CO", "PAZS"),
        ("div idiv call", "", "CPAZSO"),
        ("bsf bsr", "Z", "CPASO"),
        ("bt bts btr btc", "C", "PASO"),
        ("andn blsi blsmsk blsr bzhi", "CZSO", "PA"),
        ("bextr", "CZO", "PAS"),
        ("cmpxchg8b cmpxchg16b", "Z", ""),
        ("clc stc cmc adcx", "C", ""),
        ("adox", "O", ""),
        ("sahf", "CPAZS", ""),
    )
    return {name: (frozenset(written), frozenset(left)) for names, written, left in rows for name in names.split()}


def reads_by_mnemonic() -> dict[str, Flags]:
    """Return the flags that each mnemonic reads: each condition of a jump, a set and a move, and the carry forms."""
    conditions = {
        "o": "O", "no": "O", "b": "C", "ae": "C", "e": "Z", "ne": "Z", "be": "CZ", "a": "CZ",
        "s": "S", "ns": "S", "p": "P", "np": "P", "l": "SO", "ge": "SO", "le": "ZSO", "g": "ZSO",
    }  # fmt: skip
    rows = {f"{start}{name}": flags for name, flags in conditions.items() for start in ("j", "set", "cmov")}
    rows |= {"fcmovb": "C", "fcmovnb": "C", "fcmove": "Z", "fcmovne": "Z", "fcmovbe": "CZ", "fcmovnbe": "CZ"}
    rows |= {"fcmovu": "P", "fcmovnu": "P", "loope": "Z", "loopne": "Z", "adox": "O", "lahf": "CPAZS"}
    rows |= {"pushf": "CPAZSO", "pushfq": "CPAZSO"}
    rows |= dict.fromkeys(("adc", "sbb", "rcl", "rcr", "cmc", "adcx"), "C")
    return {name: frozenset(flags) for name, flags in rows.items()}


EFFECTS = effects_by_mnemonic()
READS = reads_by_mnemonic()
ZERO_COUNTS = frozenset({"tzcnt", "lzcnt"})
SHIFTS = frozenset({"shl", "sal", "shr", "sar", "shld", "shrd"})
DOUBLE_SHIFTS = frozenset({"shld", "shrd"})
ROTATES = frozenset({"rol", "ror", "rcl", "rcr"})

# The findings of the control: the flags that each function reads undefined, below x86-64-v3 and from it on.
CONTROL: dict[str, tuple[str, str]] = {
    "read_carry_of_tzcnt": ("CF", ""),
    "read_overflow_of_shift": ("OF", "OF"),
    "read_sign_of_multiply": ("SF", "SF"),
    "read_carry_after_call": ("CF", "CF"),
    "read_zero_in_cold_part()": ("ZF", "ZF"),
    "read_defined_flags": ("", ""),
    "read_sign_beside_end": ("", ""),
    "end_process": ("", ""),
}
# The prefix of an indirect jump to a case of a switch (the scope).
SWITCH_PREFIX = "notrack"

# The start of a function: its symbol and 0, or its section and its offset there.
type Entry = tuple[str, int]


@dataclass(frozen=True, slots=True)
class Finding:
    """One read of an undefined flag: the function, the line that objdump prints, and the names of the flags."""

    function: str
    shown: str
    flags: tuple[str, ...]


@dataclass(frozen=True, slots=True)
class Scan:
    """The scan of one object: its counts, its findings, and the reason when the object does not read.

    `ending` holds the symbols of the functions of the object that cannot return, and `returning` the symbols of its
    other functions (the scope).
    """

    functions: int = 0
    instructions: int = 0
    findings: tuple[Finding, ...] = ()
    refusal: str = ""
    ending: frozenset[str] = frozenset()
    returning: frozenset[str] = frozenset()


def shift_effect(mnemonic: str, operands: Sequence[object]) -> Effect:
    """Return the effect of a shift or a rotate (the claim).

    OF has a stated value only for the count 1, and AF has none after a shift.  A count in CL can be zero, and the
    instruction then writes no flag, so a flag that was undefined before it stays undefined.
    """
    from assay.readers import objdump

    values = 2 if mnemonic in DOUBLE_SHIFTS else 1
    count = operands[-1] if len(operands) > values else objdump.Immediate(1)
    is_rotate = mnemonic in ROTATES
    if not isinstance(count, objdump.Immediate):
        return (NONE, frozenset("O" if is_rotate else "AO"))
    written = "C" if is_rotate else "CPZS"
    left = "" if is_rotate else "A"
    if count.value == 1:
        return (frozenset(written + "O"), frozenset(left))
    return (frozenset(written), frozenset(left + "O"))


def effect_of(mnemonic: str, operands: Sequence[object], is_below_v3: bool) -> Effect:
    """Return the effect of an instruction on the flags, at the level of its object (the levels)."""
    if mnemonic in ZERO_COUNTS:
        return LEAVES_ALL if is_below_v3 else (frozenset("CZ"), frozenset("PASO"))
    if mnemonic in SHIFTS or mnemonic in ROTATES:
        return shift_effect(mnemonic, operands)
    return EFFECTS.get(mnemonic, KEEPS)


def can_return(flow) -> bool:
    """Tell whether a function has a return or a jump out of it (the scope)."""
    if any(instruction.mnemonic == "ret" for items in flow.parts for instruction in items):
        return True
    leaving = (flow.parts[part][index] for part, index in flow.callees)
    return any(instruction.is_jump and SWITCH_PREFIX not in instruction.prefixes for instruction in leaving)


def callee_entry(instruction, section: str) -> Entry | None:
    """Return the start of the function that a call in a section names, or None for a call through a register.

    A relocation names the callee by its symbol, or by its section and its offset there.  A call with no relocation
    names an address of its own section.
    """
    from assay.guard.engines.elf import codegen_shapes as shapes

    if instruction.symbol is None:
        address = shapes.target_address(instruction)
        return None if address is None else (section, address)
    if instruction.symbol.startswith("."):
        return (instruction.symbol, instruction.addend + shapes.JUMP_FIELD)
    return (instruction.symbol, 0)


def undefined_reads(code, flow, is_below_v3: bool, ending: frozenset[Entry]) -> list[tuple[str, Flags]]:
    """Return the line and the undefined flags of each read of such a flag in one function (the scope).

    A flag is undefined at a place when it is undefined on one path to the place or more.  The walk goes from the
    entry until no set grows, and then from each place that it did not reach.  A call of a function of `ending` ends
    its path.
    Complexity: linear in the edges of the function, times the six flags.
    """
    from assay.guard.engines.elf import codegen_shapes as shapes

    places = [(part, index) for part, items in enumerate(flow.parts) for index in range(len(items))]
    sections = [part.section for part in code.parts()]
    ends = {
        place
        for place in flow.callees
        if flow.parts[place[0]][place[1]].mnemonic == "call"
        and callee_entry(flow.parts[place[0]][place[1]], sections[place[0]]) in ending
    }
    effects = {
        place: effect_of(flow.parts[place[0]][place[1]].mnemonic, flow.parts[place[0]][place[1]].operands, is_below_v3)
        for place in places
    }
    before: dict[tuple[int, int], Flags] = {}
    for start in (shapes.ENTRY, *places):
        if start in before or start not in effects:
            continue
        before[start] = ALL
        pending = [start]
        while pending:
            place = pending.pop()
            written, left = effects[place]
            after = (before[place] - written) | left
            for target in () if place in ends else flow.successors[place]:
                held = before.get(target)
                if held is None or not after <= held:
                    before[target] = after if held is None else held | after
                    pending.append(target)
    found: list[tuple[str, Flags]] = []
    for place in places:
        instruction = flow.parts[place[0]][place[1]]
        flags = before[place] & READS.get(instruction.mnemonic, NONE)
        if flags:
            found.append((instruction.shown, flags))
    return found


def scan_object(path: str, is_below_v3: bool, ending_elsewhere: frozenset[str] = frozenset()) -> Scan:
    """Return the scan of one object (the objects).

    `ending_elsewhere` holds the symbols of functions of other objects that cannot return.
    """
    from assay.guard.engines.elf import codegen_shapes as shapes
    from assay.readers import objdump

    try:
        functions = objdump.functions(path)
    except objdump.ObjdumpError as problem:
        return Scan(refusal=str(problem))
    codes = shapes.codes_of(functions, keeps_arguments=True)
    flows = {name: shapes.flow_of(code) for name, code in codes.items()}
    ending: set[str] = set()
    returning: set[str] = set()
    entries: set[Entry] = set()
    for function in functions:
        name, is_cold = shapes.function_name(function.name, keeps_arguments=True)
        if is_cold or not function.instructions:
            continue
        if can_return(flows[name]):
            returning.add(function.symbol)
        else:
            ending.add(function.symbol)
            entries |= {(function.symbol, 0), (function.section, function.instructions[0].offset)}
    entries |= {(symbol, 0) for symbol in ending_elsewhere - returning}
    findings = [
        Finding(name, shown, tuple(f"{flag}F" for flag in sorted(flags)))
        for name, code in codes.items()
        for shown, flags in undefined_reads(code, flows[name], is_below_v3, frozenset(entries))
    ]
    instructions = sum(len(items) for flow in flows.values() for items in flow.parts)
    return Scan(len(codes), instructions, tuple(findings), "", frozenset(ending), frozenset(returning))


def is_level_below_v3(words: Sequence[str]) -> bool:
    """Tell whether the words of a compile command give a level below x86-64-v3 with no BMI1 (the levels)."""
    levels = [word for word in words if word.startswith(MARCH)]
    return bool(levels) and levels[-1] in BELOW_V3 and BMI1 not in words


def library_objects(build: Path) -> dict[str, dict[str, bool]]:
    """Return the objects of each target of LIBRARIES, each with True for a level below x86-64-v3 (the objects)."""
    from assay.readers import compdb

    found: dict[str, dict[str, bool]] = {library: {} for library in LIBRARIES}
    for entry in compdb.entries(build):
        for library, objects in found.items():
            if entry.output is not None and f"/CMakeFiles/{library}.dir/" in entry.output:
                objects[entry.output] = is_level_below_v3(entry.argv())
    return found


def compiler_of(build: Path) -> str:
    """Return the C++ compiler of the build, from its cache.

    Raises:
        ValueError: If the cache names no compiler
    """
    for line in build.joinpath("CMakeCache.txt").read_text().splitlines():
        if line.startswith("CMAKE_CXX_COMPILER:"):
            return line.split("=", 1)[1]
    raise ValueError(f"{build}/CMakeCache.txt names no CMAKE_CXX_COMPILER: configure the build first")


def control_problems(build: Path, root: Path) -> list[str]:
    """Return a line for each function of the control whose findings are not its row of CONTROL (the control)."""
    problems: list[str] = []
    with tempfile.TemporaryDirectory(prefix="undefined-flags-") as scratch:
        obj = Path(scratch) / "control.o"
        command = [compiler_of(build), "-c", str(root / CONTROL_SOURCE), "-o", str(obj)]
        done = subprocess.run(command, capture_output=True, text=True, check=False)
        if done.returncode != 0:
            return [f"the control {CONTROL_SOURCE} does not assemble: {done.stderr.strip()}"]
        for column, is_below_v3 in enumerate((True, False)):
            scan = scan_object(str(obj), is_below_v3)
            if scan.refusal or scan.functions != len(CONTROL):
                return [f"the control has {scan.functions} functions, not {len(CONTROL)}. {scan.refusal}"]
            for function, row in CONTROL.items():
                found = " ".join(flag for item in scan.findings if item.function == function for flag in item.flags)
                if found != row[column]:
                    problems.append(
                        f"the control {function} {'below' if is_below_v3 else 'from'} x86-64-v3 gives the undefined "
                        f"reads {found or 'none'}, and its row is {row[column] or 'none'}"
                    )
    return problems


def check_libraries(build: Path) -> tuple[list[Scan], list[str]]:
    """Return the scan of each object of the libraries, and each problem of them (the claim, the objects)."""
    libraries = library_objects(build)
    problems = [f"the build has no object of the target {name}" for name, objects in libraries.items() if not objects]
    levels = {path: is_below for objects in libraries.values() for path, is_below in objects.items()}
    problems += [f"{path} does not exist: build the libraries first" for path in levels if not Path(path).exists()]
    if problems:
        return [], problems
    # The largest object goes first, so no process starts a long scan when the others end.
    paths = sorted(levels, key=lambda path: (-Path(path).stat().st_size, path))
    with ProcessPoolExecutor(WORKERS) as pool:
        scans = dict(zip(paths, pool.map(scan_object, paths, [levels[path] for path in paths]), strict=True))
        # A callee of a different object can end the path of a call.  So an object with a finding goes through the
        # scan again with the functions of each object that cannot return.  A symbol that also names a function that
        # returns, such as a local function of a second object, stays out.
        ending = frozenset(symbol for scan in scans.values() for symbol in scan.ending)
        ending -= {symbol for scan in scans.values() for symbol in scan.returning}
        found = [path for path in paths if scans[path].findings]
        scans |= zip(
            found,
            pool.map(scan_object, found, [levels[path] for path in found], [ending] * len(found)),
            strict=True,
        )
    problems += [f"{path} does not read: {scan.refusal}" for path, scan in scans.items() if scan.refusal]
    named = [(path, finding) for path, scan in scans.items() for finding in scan.findings]
    problems += [
        f"{path}: {finding.function} reads {' and '.join(finding.flags)}, which no instruction gave a stated value: "
        f"{finding.shown}"
        for path, finding in named[:MOST_NAMED]
    ]
    if named:
        problems.append(
            f"{len(named)} reads of an undefined flag.  Test the value itself, for example with TEST, before the read"
        )
    return list(scans.values()), problems


def main(arguments: Sequence[str]) -> int:
    """Check the control and the objects of a build, and print the verdict."""
    parser = argparse.ArgumentParser(prog="check_undefined_flags.py")
    parser.add_argument("build", type=Path)
    parser.add_argument("root", type=Path)
    try:
        options = parser.parse_args(arguments)
    except SystemExit:
        return 2
    build, root = options.build.resolve(), options.root.resolve()
    sys.path.insert(0, str(root / "utils"))
    problems = control_problems(build, root)
    scans, found = check_libraries(build)
    problems += found
    for problem in problems:
        print(f"check_undefined_flags: {problem}")
    if problems:
        return 1
    print(
        f"check_undefined_flags: none of the {sum(scan.instructions for scan in scans)} instructions in "
        f"{sum(scan.functions for scan in scans)} functions of {len(scans)} objects reads an undefined flag, and the "
        f"control gives its {len(CONTROL)} rows."
    )
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

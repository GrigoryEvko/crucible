"""Compile the lowering probes of the base for each level of x86-64 and for aarch64, and refuse each call with no row.

usage: check_lowering.py BUILD_DIR SOURCE_ROOT [--write | --self-test]

Probes
    The units of test/lowering (UNITS) call the doors of the base headers:
    the counts of bits, the query of the vector extensions of the CPU, the
    fused multiply-add, the square root, the division and the shifts of 128
    bits, the atomic cell, the copy and the fill of memory, and the request
    for a line to write.  Each function has one door as its body.

Targets
    The check compiles each unit with -c for each target (targets_of()): the
    levels x86-64, x86-64-v2, x86-64-v3 and x86-64-v4 with the compiler of
    the build (X86_TARGETS), and aarch64 with the cross compiler of the
    toolchain file cmake/Toolchain-gcc16-aarch64.cmake.  aarch64 compiles
    with the words of an aarch64 build: the floor Armv8.1-A with the LSE
    atomics and -mno-outline-atomics, from the cache entry FLOOR_ENTRY of the
    build (CMakeLists.txt, the floor of aarch64).  The words of the compile
    come from the command of REFERENCE_UNIT in the compile database of the
    build.  The check drops the words of the quarantine plugin, of a
    sanitizer and of a level (DROPPED_PREFIXES), and for aarch64 also each
    word of x86-64 (X86_PREFIXES).  It puts -O2 and the words of the target
    at the end, so a probe shows the lowering of a product build.  A host
    with no cross compiler fails, and the message names the setup command
    that builds it (SETUP_COMMAND).  A skip would hide that gap.

Calls
    A call of an object is an undefined name of its symbols that no archive
    of the build defines, such as a function of the base that a unit does
    not compile in line.  A call that the support library of the compiler of
    the target gives (libgcc.a and libgcc_eh.a) has the kind support-ratchet.
    Each other call, such as memcpy of the C library, has the kind
    compiler-ratchet (the calls of the compiler of
    assay.guard.engines.elf.artifact_symbols).

Requests
    Each function of the unit hints asks for a line in the state that lets a
    store change it (WRITE_REQUESTS).  Its code must hold the instruction of
    its target for that: prefetchw on x86-64 and prfm pstl1keep on aarch64.
    A request for a shared copy, such as prefetcht0, does not count.

Rows
    utils/ledgers/artifact-symbols.txt holds the rows of the probes, with the
    path @probe/TARGET/UNIT:
        @probe/TARGET/UNIT | compiler-ratchet|support-ratchet | 1 | CALL | REASON
    Each object is one member, so a row has the count 1.  The check refuses
    each call that no row of its target, its unit and its kind holds.  A row
    whose call goes passes, and the check names it, so a write removes it.
    --write writes the rows of the probes into the ledger: each call gets a
    row, a held row keeps its reason, and each other row of the path @probe/
    goes.  A person then writes the reason of each new row with
    `python3 utils/bin/guard write --rule artifact-symbols --row CALL --kind KIND --reason TEXT`.

Self-test
    --self-test compiles the unit bits and a planted unit at x86-64 and at
    x86-64-v2 against an empty set of rows (self_test()).  The planted unit
    calls the builtin of the count of bits with no door.  That builtin must
    call __popcountdi2 of the support library at x86-64, the verdict must
    refuse that call, and the builtin must make no call at x86-64-v2.  The
    bit doors of the unit bits must make no call at the two levels.  A
    planted raw query of a CPU feature must read __cpu_model of the support
    library at x86-64, and the unit cpu must make no call there.  For
    aarch64 it compiles a planted unit with a raw atomic add below the floor,
    at Armv8-A with outline atomics.  That add must call the outline atomic
    __aarch64_ldadd8_acq_rel of the support library.  The unit atomics must
    make no call at the floor, and the platform header must refuse a target
    below the floor.  A planted raw shift of 128 bits in a cold function must
    call __ashlti3 at the floor, and the shift doors of the unit wide must
    make no call there.  The source src/fixy/os/SpinBudget.cpp must call no
    shift helper at the floor: its start code shifts the word of 128 bits of
    the wait budget, which GCC lowered to __ashlti3 before the shift door.

Exit status: 0 when each call has a row, 1 when a call has no row, a probe does not compile or the cross compiler is
absent, 2 on a usage error.  Complexity: one compile and one read of the symbols for each unit and each target.
"""

from __future__ import annotations

import os
import subprocess
import sys
import tempfile
from collections.abc import Iterable, Mapping, Sequence
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass
from pathlib import Path
from typing import TYPE_CHECKING

if TYPE_CHECKING:
    from assay.readers import compdb

# The most compiles at the same time.  test/CMakeLists.txt asks ctest for the same number of processors.
COMPILES = 8


@dataclass(frozen=True, slots=True)
class Target:
    """One target of the probe: its name in the row path, the words of its level, and its compiler.

    A target with `is_aarch64` compiles with the cross compiler of aarch64, and the other targets with the compiler
    of the build.
    """

    name: str
    words: tuple[str, ...]
    is_aarch64: bool = False


REFERENCE_UNIT = "test/fixy/test_host_profile.cpp"
UNITS = ("atomics", "bits", "cpu", "float", "hints", "memory", "wide")
AARCH64 = "aarch64"
# The functions of the unit hints that ask for a line to write, and the first bytes of the instruction for it (the
# requests): prefetchw with a base register is 0F 0D /1, and prfm pstl1keep with a base register is the word F9800010
# with the register in bits 5 to 9 and the line in bits 10 to 21.
HINT_UNIT = "hints"
WRITE_REQUESTS = ("own_first_line", "own_second_line")
PREFETCHW_OPCODE = b"\x0f\x0d"
PREFETCHW_FIELD = 1
PRFM_PSTL1KEEP = 0xF9800010
PRFM_FIXED_BITS = 0xFFC0001F
X86_TARGETS = (
    Target("x86-64", ("-march=x86-64",)),
    Target("x86-64-v2", ("-march=x86-64-v2",)),
    Target("x86-64-v3", ("-march=x86-64-v3",)),
    Target("x86-64-v4", ("-march=x86-64-v4",)),
)
# The cache entry of the build with the floor word and the atomic flags of an aarch64 build (CMakeLists.txt).
FLOOR_ENTRY = "CRUCIBLE_AARCH64_FLOOR_FLAGS"
CROSS_TRIPLET = "aarch64-linux-gnu"
OPTIMIZATION = "-O2"
DROPPED_PREFIXES = ("-fplugin", "-fsanitize", "-fno-sanitize", "-DCRUCIBLE_QUARANTINE_ACTIVE", "-march=", "-mtune=")
X86_PREFIXES = ("-fcf-protection", "-m")
SUPPORT_FILES = ("libgcc.a", "libgcc_eh.a")
PROBE_PREFIX = "@probe/"
RULE = "artifact-symbols"
SETUP_COMMAND = f"python3 utils/bin/setup gcc PREFIX --target {CROSS_TRIPLET}"
WRITE_FLAG = "--write"
SELF_TEST_FLAG = "--self-test"
REASON_COMMAND = "python3 utils/bin/guard write --rule artifact-symbols --row CALL --kind KIND --reason TEXT"
# The planted unit of the self-test: the builtin of the count of bits with no door, which calls the support library at
# x86-64.  The self-test writes it into its scratch folder, so no probe of the tree holds it.
RAW_POPCOUNT_UNIT = "raw_popcount"
RAW_POPCOUNT_SOURCE = """\
namespace lowering {

int count_raw_bits(unsigned long long value) noexcept;

}  // namespace lowering

int lowering::count_raw_bits(unsigned long long value) noexcept { return __builtin_popcountg(value); }
"""
# The planted units of the aarch64 cases of the self-test: a raw atomic add, which calls an outline atomic of the
# support library below the floor, and a unit that includes only the platform header, which refuses that target.
RAW_ATOMIC_UNIT = "raw_atomic"
RAW_ATOMIC_SOURCE = """\
namespace lowering {

long add_raw(long* cell) noexcept;

}  // namespace lowering

long lowering::add_raw(long* cell) noexcept { return __atomic_fetch_add(cell, 1, __ATOMIC_ACQ_REL); }
"""
# A raw shift of 128 bits by a variable count in a cold function, which GCC compiles for size, so it calls __ashlti3 on
# aarch64.
RAW_SHIFT_UNIT = "raw_shift"
RAW_SHIFT_SOURCE = """\
namespace lowering {

__extension__ using Wide = unsigned __int128;
[[gnu::cold]] Wide shift_raw(Wide value, int count) noexcept;

}  // namespace lowering

lowering::Wide lowering::shift_raw(Wide value, int count) noexcept { return value << count; }
"""
# The source whose start code shifts the word of 128 bits of nanoseconds_of (foundation/os/WaitBudget.h).  GCC
# compiled that shift as a call of __ashlti3 on aarch64 before the shift door, so the self-test compiles the source
# itself: a small unit with the same call does not give the call.
SPIN_BUDGET_UNIT = "spin_budget"
SPIN_BUDGET_SOURCE = "src/fixy/os/SpinBudget.cpp"
SHIFT_HELPERS = frozenset({"__ashlti3", "__lshrti3", "__ashrti3"})
# The raw query of a CPU feature, which reads __cpu_model of the support library on x86_64.
RAW_CPU_UNIT = "raw_cpu"
RAW_CPU_SOURCE = """\
namespace lowering {

bool runs_raw_avx2() noexcept;

}  // namespace lowering

bool lowering::runs_raw_avx2() noexcept { return __builtin_cpu_supports("avx2"); }
"""
PLATFORM_UNIT = "platform"
PLATFORM_SOURCE = "#include <foundation/Platform.h>\n"
PLATFORM_REFUSAL = "the floor of aarch64 is Armv8.1-A with the LSE atomics"
# The target below the floor of the self-test: Armv8-A with no LSE, and the outline atomics on.
BELOW_FLOOR = Target("aarch64-armv8-a", ("-march=armv8-a", "-moutline-atomics"), is_aarch64=True)


def say(text: str) -> None:
    """Print one line of the check."""
    print(f"check_lowering: {text}")


def cross_compiler() -> Path:
    """Return the C++ cross compiler of aarch64 that cmake/Toolchain-gcc16-aarch64.cmake resolves.

    Raises:
        RuntimeError: If the compiler is absent
    """
    from assay.setup import gcc

    compiler = gcc.cross_toolchain_compilers(gcc.CROSS_TARGETS[CROSS_TRIPLET])[1]
    if not compiler.is_file():
        raise RuntimeError(
            f"the cross compiler {compiler} of {CROSS_TRIPLET} is absent, so the probe cannot read the lowering of "
            f"aarch64.  Build it with `{SETUP_COMMAND}`"
        )
    return compiler


def aarch64_floor(build: Path) -> tuple[str, ...]:
    """Return the floor word and the atomic flags of an aarch64 build, from the cache entry FLOOR_ENTRY of the build.

    Raises:
        RuntimeError: If the cache of the build holds no such entry
    """
    from assay.readers import cmake as cmake_reader

    try:
        value = cmake_reader.cache_value(build, FLOOR_ENTRY)
    except cmake_reader.CmakeError as problem:
        raise RuntimeError(f"the cache of {build} cannot be read: {problem}") from problem
    if not value:
        raise RuntimeError(
            f"the cache of {build} holds no {FLOOR_ENTRY}, so the probe has no words of an aarch64 build.  Configure "
            "the build again, so CMakeLists.txt writes the entry"
        )
    return tuple(value.split(";"))


def targets_of(build: Path) -> tuple[Target, ...]:
    """Return each target of the probe: X86_TARGETS, and aarch64 with the words of an aarch64 build."""
    return (*X86_TARGETS, Target(AARCH64, aarch64_floor(build), is_aarch64=True))


def unit_sources(root: Path, units: Sequence[str] = UNITS) -> tuple[tuple[str, Path], ...]:
    """Return the name and the source in test/lowering of each unit."""
    return tuple((unit, root / "test" / "lowering" / f"{unit}.cpp") for unit in units)


def probe_words(entry_words: Sequence[str], source: Path, target: Target, compiler: str, obj: Path) -> list[str]:
    """Return the words of the compile of one source for one target, from the words of the reference command."""
    words = [compiler]
    index = 1
    while index < len(entry_words):
        word = entry_words[index]
        index += 1
        if word in ("-o", "-MF", "-MT") and index < len(entry_words):
            if word == "-o":
                words += [word, str(obj)]
            index += 1
        elif word == "-MD":
            continue
        elif word.endswith(REFERENCE_UNIT):
            words.append(str(source))
        elif word.startswith(DROPPED_PREFIXES) or (target.is_aarch64 and word.startswith(X86_PREFIXES)):
            continue
        else:
            words.append(word)
    return [*words, OPTIMIZATION, *target.words]


def defined_names(path: Path) -> frozenset[str]:
    """Return each global name that a member of an archive defines with a section."""
    from assay.readers import elf

    return frozenset(
        symbol.name
        for member in elf.members(path)
        for symbol in member.symbols()
        if symbol.is_defined and not symbol.is_local and symbol.name
    )


def support_names(compiler: str) -> frozenset[str]:
    """Return each function of the support library of a compiler (SUPPORT_FILES).

    Raises:
        RuntimeError: If the compiler names no file of the support library
    """
    from assay.guard.engines.elf import artifact_symbols

    names: frozenset[str] = frozenset()
    for name in SUPPORT_FILES:
        path = artifact_symbols.found_file(compiler, name)
        if path is None:
            raise RuntimeError(f"{compiler} names no {name}, so the check cannot tell the support library")
        names |= defined_names(path)
    return names


def calls_of(obj: Path, tree: frozenset[str]) -> list[str]:
    """Return each call of an object: an undefined name that no archive of the build defines (the calls)."""
    from assay.guard.engines.elf import artifact_symbols
    from assay.readers import elf

    with elf.mapped(obj) as member:
        undefined = {symbol.name for symbol in member.symbols() if symbol.is_undefined and symbol.name}
    return sorted(name for name in undefined - tree if not artifact_symbols.is_linker_name(name))


def function_bytes(obj: Path, part: str) -> bytes:
    """Return the bytes of the one function of an object whose name holds part, or no bytes when it holds none."""
    from assay.readers import elf

    with elf.mapped(obj) as member:
        named = [one for one in member.symbols() if one.is_function and one.is_defined and part in one.name]
        if len(named) != 1:
            return b""
        section = member.sections()[named[0].section]
        first = named[0].value - section.address
        return bytes(member.data(section)[first : first + named[0].size])


def asks_to_write(code: bytes, target: Target) -> bool:
    """Tell whether the code of a function holds the request of its target for a line to write (the requests)."""
    if target.is_aarch64:
        words = (int.from_bytes(code[at : at + 4], "little") for at in range(0, len(code) - 3, 4))
        return any(word & PRFM_FIXED_BITS == PRFM_PSTL1KEEP for word in words)
    at = code.find(PREFETCHW_OPCODE)
    return 0 <= at < len(code) - 2 and code[at + 2] >> 3 & 7 == PREFETCHW_FIELD


def hint_problems(scratch: Path, targets: Sequence[Target]) -> list[str]:
    """Return each function of the unit hints whose code asks for no line to write (the requests)."""
    return [
        f"{target.name}/{HINT_UNIT}: the code of {name} holds no request for a line to write, so the store after it "
        "needs a second request"
        for target in targets
        for name in WRITE_REQUESTS
        if not asks_to_write(function_bytes(scratch / f"{target.name}-{HINT_UNIT}.o", name), target)
    ]


def tree_archives(build: Path, entries: Iterable[compdb.CompileEntry]) -> list[Path]:
    """Return the archive of each library of the root CMakeLists.txt, from the compile database of the build.

    The objects of such a library are in CMakeFiles/TARGET.dir of the build, and its archive is libTARGET.a.  The
    function does not list the build directory.  Other tests make and remove files there at the same time, so the read
    set of the test (assay.loop.readset) would not settle, and `loop test` would run the test on each call.

    Raises:
        RuntimeError: If the build holds no such archive
    """
    start = f"{build}/CMakeFiles/"
    objects = (entry.output.removeprefix(start) for entry in entries if entry.output and entry.output.startswith(start))
    targets = {path.partition("/")[0].removesuffix(".dir") for path in objects}
    archives = [path for target in sorted(targets) if (path := build / f"lib{target}.a").is_file()]
    if not archives:
        raise RuntimeError(f"{build} holds no archive of a library of the root CMakeLists.txt.  Build the tree first")
    return archives


def probe_calls(
    build: Path,
    scratch: Path,
    units: Sequence[tuple[str, Path]],
    targets: Sequence[Target],
) -> dict[tuple[str, str, str], int]:
    """Compile each unit for each target, and return the count of each key of a call: its path, its kind and its name.

    Each unit is its name in the row path and its source.  At most COMPILES compiles run at the same time, and each one
    holds a slot of the jobserver of the test.

    Raises:
        RuntimeError: If the build holds no REFERENCE_UNIT and no archive, a compile fails, or a compiler is absent
    """
    from assay.core import jobserver
    from assay.guard.engines.elf import artifact_symbols
    from assay.readers import compdb

    entries = compdb.entries(build)
    entry = next((item for item in entries if item.file.endswith("/" + REFERENCE_UNIT)), None)
    if entry is None:
        raise RuntimeError(f"the compile database of {build} holds no {REFERENCE_UNIT}")
    entry_words = list(entry.argv())
    tree = frozenset().union(*(defined_names(path) for path in tree_archives(build, entries)))
    cross = str(cross_compiler()) if any(target.is_aarch64 for target in targets) else ""
    compilers = {target.name: cross if target.is_aarch64 else entry_words[0] for target in targets}
    support = {compiler: support_names(compiler) for compiler in set(compilers.values())}

    def calls_of_probe(probe: tuple[Target, str, Path]) -> list[tuple[str, str, str]]:
        """Compile one unit for one target, and return the key of each call."""
        target, unit, source = probe
        compiler = compilers[target.name]
        obj = scratch / f"{target.name}-{unit}.o"
        words = probe_words(entry_words, source, target, compiler, obj)
        with jobserver.held_slot():
            done = subprocess.run(words, cwd=entry.directory, capture_output=True, text=True, check=False)
        if done.returncode != 0:
            raise RuntimeError(f"the probe {unit} does not compile for {target.name}:\n{done.stderr[-6000:]}")
        ratchets = (artifact_symbols.COMPILER_RATCHET, artifact_symbols.SUPPORT_RATCHET)
        path = f"{PROBE_PREFIX}{target.name}/{unit}"
        return [(path, ratchets[name in support[compiler]], name) for name in calls_of(obj, tree)]

    probes = [(target, unit, source) for target in targets for unit, source in units]
    with ThreadPoolExecutor(max_workers=COMPILES) as pool:
        return {key: 1 for keys in pool.map(calls_of_probe, probes) for key in keys}


def verdict(
    found: Mapping[tuple[str, str, str], int], held: Mapping[tuple[str, str, str], int]
) -> tuple[list[str], list[str]]:
    """Return the problems of the calls against the rows, and the notes of the rows whose call goes."""
    problems = [
        f"{path.removeprefix(PROBE_PREFIX)}: the call {name} of the kind {kind} has no row.  Move the door to an "
        f"instruction, or write the rows with `check_lowering.py BUILD_DIR SOURCE_ROOT {WRITE_FLAG}` and give each new "
        f"row its reason with `{REASON_COMMAND}`"
        for (path, kind, name), count in sorted(found.items())
        if count > held.get((path, kind, name), 0)
    ]
    notes = [
        f"{path.removeprefix(PROBE_PREFIX)}: the row {kind} {name} holds no call of the probe, and a write removes it"
        for path, kind, name in sorted(set(held) - set(found))
    ]
    return problems, notes


def write_rows(root: Path, found: Mapping[tuple[str, str, str], int]) -> int:
    """Write the rows of the probes into the ledger: each call gets a row, and each other row of @probe/ goes."""
    from dataclasses import replace

    from assay.core import ledger as rule_ledger

    rule = rule_ledger.rule_of(RULE)
    ledger = rule_ledger.read(rule, root)
    base = {key: entry for key, entry in ledger.base.items() if not key.path.startswith(PROBE_PREFIX)}
    for (path, kind, name), count in found.items():
        key = rule_ledger.Key(path, kind, name)
        held = ledger.base.get(key)
        base[key] = rule_ledger.Entry(key, count, held.reason if held is not None else "")
    rule_ledger.store(replace(ledger, base=base), root)
    say(f"wrote {len(found)} rows of the probes into {rule_ledger.shown_path(RULE)}")
    return 0


def held_rows(root: Path) -> dict[tuple[str, str, str], int]:
    """Return the count of each row of the ledger with the path @probe/."""
    from assay.core import ledger as rule_ledger

    ledger = rule_ledger.read(rule_ledger.rule_of(RULE), root)
    return {
        (key.path, key.kind, key.entity): int(value)
        for key, value in ledger.expected().items()
        if key.path.startswith(PROBE_PREFIX)
    }


def refusal_of(build: Path, scratch: Path, unit: tuple[str, Path], target: Target) -> str:
    """Return the text of the failed compile of one unit for one target, or an empty text when the unit compiles."""
    try:
        probe_calls(build, scratch, (unit,), (target,))
    except RuntimeError as problem:
        return str(problem)
    return ""


def self_test(build: Path, root: Path) -> int:
    """Hold the refusal of a call of the probe with no row, the doors with no call, and the floor of aarch64.

    The x86 cases compile the unit bits and the planted unit RAW_POPCOUNT_SOURCE at x86-64 and x86-64-v2 against an
    empty set of rows.  The planted unit calls the builtin of the count with no door.  At x86-64 that builtin calls
    __popcountdi2 of the support library, and the verdict refuses the call.  At x86-64-v2 it is the instruction popcnt,
    with no call.  The unit bits makes no call at the two levels: the popcount door is the SWAR form at x86-64.  The
    planted unit RAW_CPU_SOURCE reads __cpu_model at x86-64, and the unit cpu makes no call there.  The aarch64 cases
    compile the planted unit RAW_ATOMIC_SOURCE below the floor (BELOW_FLOOR), where its atomic add calls an outline
    atomic of the support library, and the unit atomics at the floor, where it makes no call.  The planted unit
    PLATFORM_SOURCE must not compile below the floor.  At the floor, the planted unit RAW_SHIFT_SOURCE calls __ashlti3
    from its cold function, the unit wide makes no call, and SPIN_BUDGET_SOURCE calls no shift helper.  The last case
    holds that no compile of the probe lists the build directory (tree_archives()).
    """
    from assay.guard.engines.elf import artifact_symbols

    listed: set[str] = set()

    def note_listing(event: str, arguments: tuple[object, ...]) -> None:
        """Keep the path of each directory that this process lists."""
        if event in ("os.listdir", "os.scandir"):
            listed.add(os.path.normpath(str(arguments[0])))

    sys.addaudithook(note_listing)
    with tempfile.TemporaryDirectory(prefix="lowering-self-") as scratch:
        folder = Path(scratch)
        planted: dict[str, Path] = {}
        for unit, text in (
            (RAW_POPCOUNT_UNIT, RAW_POPCOUNT_SOURCE),
            (RAW_ATOMIC_UNIT, RAW_ATOMIC_SOURCE),
            (RAW_SHIFT_UNIT, RAW_SHIFT_SOURCE),
            (RAW_CPU_UNIT, RAW_CPU_SOURCE),
            (PLATFORM_UNIT, PLATFORM_SOURCE),
        ):
            planted[unit] = folder / f"{unit}.cpp"
            planted[unit].write_text(text, encoding="utf-8")
        try:
            floor = Target(AARCH64, aarch64_floor(build), is_aarch64=True)
            bit_units = (
                *unit_sources(root, ("bits", "cpu")),
                (RAW_POPCOUNT_UNIT, planted[RAW_POPCOUNT_UNIT]),
                (RAW_CPU_UNIT, planted[RAW_CPU_UNIT]),
            )
            found = probe_calls(build, folder, bit_units, X86_TARGETS[:2])
            found |= probe_calls(build, folder, ((RAW_ATOMIC_UNIT, planted[RAW_ATOMIC_UNIT]),), (BELOW_FLOOR,))
            floor_units = (
                *unit_sources(root, ("atomics", "wide")),
                (RAW_SHIFT_UNIT, planted[RAW_SHIFT_UNIT]),
                (SPIN_BUDGET_UNIT, root / SPIN_BUDGET_SOURCE),
            )
            found |= probe_calls(build, folder, floor_units, (floor,))
        except RuntimeError as problem:
            say(str(problem))
            return 1
        refusal = refusal_of(build, folder, (PLATFORM_UNIT, planted[PLATFORM_UNIT]), BELOW_FLOOR)
    raw = (f"{PROBE_PREFIX}x86-64/{RAW_POPCOUNT_UNIT}", artifact_symbols.SUPPORT_RATCHET, "__popcountdi2")
    outline = (
        f"{PROBE_PREFIX}{BELOW_FLOOR.name}/{RAW_ATOMIC_UNIT}",
        artifact_symbols.SUPPORT_RATCHET,
        "__aarch64_ldadd8_acq_rel",
    )
    problems, _ = verdict(found, {})
    cases = (
        ("the probe does not list the build directory, so its read set settles", str(build) not in listed),
        ("the raw builtin of the count calls __popcountdi2 of the support library at x86-64", raw in found),
        (
            "the verdict refuses that call with no row",
            any(f"x86-64/{RAW_POPCOUNT_UNIT}: the call __popcountdi2" in item for item in problems),
        ),
        (
            "the raw builtin makes no call at x86-64-v2",
            not any(path.endswith(f"x86-64-v2/{RAW_POPCOUNT_UNIT}") for path, _, _ in found),
        ),
        ("the bit doors make no call at x86-64", not any(path.endswith("/x86-64/bits") for path, _, _ in found)),
        ("the bit doors make no call at x86-64-v2", not any(path.endswith("x86-64-v2/bits") for path, _, _ in found)),
        (
            "the raw query of a CPU feature reads __cpu_model of the support library at x86-64",
            (f"{PROBE_PREFIX}x86-64/{RAW_CPU_UNIT}", artifact_symbols.SUPPORT_RATCHET, "__cpu_model") in found,
        ),
        ("the CPU door makes no call at x86-64", not any(path.endswith("/x86-64/cpu") for path, _, _ in found)),
        (
            "a raw atomic add below the floor of aarch64 calls __aarch64_ldadd8_acq_rel of the support library",
            outline in found,
        ),
        (
            "the atomic doors make no call at the floor of aarch64",
            not any(path == f"{PROBE_PREFIX}{AARCH64}/atomics" for path, _, _ in found),
        ),
        ("the platform header refuses an aarch64 target below the floor", PLATFORM_REFUSAL in refusal),
        (
            "a raw shift of 128 bits in a cold function calls __ashlti3 at the floor of aarch64",
            (f"{PROBE_PREFIX}{AARCH64}/{RAW_SHIFT_UNIT}", artifact_symbols.SUPPORT_RATCHET, "__ashlti3") in found,
        ),
        (
            "the shift doors make no call at the floor of aarch64",
            not any(path == f"{PROBE_PREFIX}{AARCH64}/wide" for path, _, _ in found),
        ),
        (
            f"the start code of {SPIN_BUDGET_SOURCE} calls no shift helper at the floor of aarch64",
            not any(
                path == f"{PROBE_PREFIX}{AARCH64}/{SPIN_BUDGET_UNIT}" and name in SHIFT_HELPERS
                for path, _, name in found
            ),
        ),
    )
    for name, holds in cases:
        say(f"{'ok  ' if holds else 'FAIL'} {name}")
    return 0 if all(holds for _, holds in cases) else 1


def main(arguments: Sequence[str]) -> int:
    """Compile the probes, judge their calls against the rows, write the rows with --write, or run --self-test."""
    is_write = WRITE_FLAG in arguments
    is_self_test = SELF_TEST_FLAG in arguments
    paths = [word for word in arguments if word not in (WRITE_FLAG, SELF_TEST_FLAG)]
    if len(paths) != 2 or (is_write and is_self_test):
        print(__doc__.splitlines()[2], file=sys.stderr)
        return 2
    build, root = Path(paths[0]).resolve(), Path(paths[1]).resolve()
    sys.path.insert(0, str(root / "utils"))
    if is_self_test:
        return self_test(build, root)
    with tempfile.TemporaryDirectory(prefix="lowering-") as scratch:
        try:
            targets = targets_of(build)
            found = probe_calls(build, Path(scratch), unit_sources(root), targets)
        except RuntimeError as problem:
            say(str(problem))
            return 1
        requests = hint_problems(Path(scratch), targets)
    if is_write:
        return write_rows(root, found)
    problems, notes = verdict(found, held_rows(root))
    problems += requests
    for line in (*problems, *notes):
        say(line)
    if problems:
        return 1
    say(f"{len(UNITS)} units for {len(targets)} targets give {len(found)} calls, and each has a row")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

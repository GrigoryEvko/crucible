"""Compile the lowering probes of the base for each level of x86-64 and for aarch64, and refuse each call with no row.

usage: check_lowering.py BUILD_DIR SOURCE_ROOT [--write | --self-test]

Probes
    The units of test/lowering (UNITS) call the doors of the base headers:
    the counts of bits, the fused multiply-add, the square root, the
    division of 128 bits, the atomic cell, and the copy and the fill of
    memory.  Each function has one door as its body.

Targets
    The check compiles each unit with -c for each target of TARGETS: the
    levels x86-64, x86-64-v2, x86-64-v3 and x86-64-v4 with the compiler of
    the build, and aarch64 at its base level, with no LSE instruction, with
    the cross compiler of the toolchain file cmake/Toolchain-gcc16-aarch64.cmake.
    The words of the compile come from the command of REFERENCE_UNIT in the
    compile database of the build.  The check drops the words of the
    quarantine plugin, of a sanitizer and of a level (DROPPED_PREFIXES), and
    for aarch64 also each word of x86-64 (X86_PREFIXES).  It puts -O2 and the
    level at the end, so a probe shows the lowering of a product build.  A
    host with no cross compiler fails, and the message names the setup
    command that builds it (SETUP_COMMAND).  A skip would hide that gap.

Calls
    A call of an object is an undefined name of its symbols that no archive
    of the build defines, such as a function of the base that a unit does
    not compile in line.  A call that the support library of the compiler of
    the target gives (libgcc.a and libgcc_eh.a) has the kind support-ratchet.
    Each other call, such as memcpy of the C library, has the kind
    compiler-ratchet (the calls of the compiler of
    assay.guard.engines.elf.artifact_symbols).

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
    bit doors of the unit bits must make no call at the two levels.

Exit status: 0 when each call has a row, 1 when a call has no row, a probe does not compile or the cross compiler is
absent, 2 on a usage error.  Complexity: one compile and one read of the symbols for each unit and each target.
"""

from __future__ import annotations

import subprocess
import sys
import tempfile
from collections.abc import Mapping, Sequence
from pathlib import Path

REFERENCE_UNIT = "test/fixy/test_host_profile.cpp"
UNITS = ("atomics", "bits", "float", "memory", "wide")
AARCH64 = "aarch64"
# Each target: its name in the row path, and the word of its level.  aarch64 compiles at the base level of its cross
# compiler, with no word of a level.
TARGETS = (
    ("x86-64", "-march=x86-64"),
    ("x86-64-v2", "-march=x86-64-v2"),
    ("x86-64-v3", "-march=x86-64-v3"),
    ("x86-64-v4", "-march=x86-64-v4"),
    (AARCH64, ""),
)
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


def unit_sources(root: Path, units: Sequence[str] = UNITS) -> tuple[tuple[str, Path], ...]:
    """Return the name and the source in test/lowering of each unit."""
    return tuple((unit, root / "test" / "lowering" / f"{unit}.cpp") for unit in units)


def probe_words(
    entry_words: Sequence[str], source: Path, target: str, level: str, compiler: str, obj: Path
) -> list[str]:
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
        elif word.startswith(DROPPED_PREFIXES) or (target == AARCH64 and word.startswith(X86_PREFIXES)):
            continue
        else:
            words.append(word)
    return [*words, OPTIMIZATION, *([level] if level else [])]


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


def probe_calls(
    build: Path,
    scratch: Path,
    units: Sequence[tuple[str, Path]],
    targets: Sequence[tuple[str, str]] = TARGETS,
) -> dict[tuple[str, str, str], int]:
    """Compile each unit for each target, and return the count of each key of a call: its path, its kind and its name.

    Each unit is its name in the row path and its source.

    Raises:
        RuntimeError: If the build holds no REFERENCE_UNIT, a compile fails, or a compiler is absent
    """
    from assay.guard.engines.elf import artifact_symbols
    from assay.readers import compdb

    entry = next((item for item in compdb.entries(build) if item.file.endswith("/" + REFERENCE_UNIT)), None)
    if entry is None:
        raise RuntimeError(f"the compile database of {build} holds no {REFERENCE_UNIT}")
    entry_words = list(entry.argv())
    tree = frozenset().union(*(defined_names(path) for path in sorted(build.glob("lib*.a"))))
    compilers = {target: entry_words[0] for target, _ in targets}
    if AARCH64 in compilers:
        compilers[AARCH64] = str(cross_compiler())
    support = {compiler: support_names(compiler) for compiler in set(compilers.values())}
    found: dict[tuple[str, str, str], int] = {}
    for target, level in targets:
        compiler = compilers[target]
        for unit, source in units:
            obj = scratch / f"{target}-{unit}.o"
            words = probe_words(entry_words, source, target, level, compiler, obj)
            done = subprocess.run(words, cwd=entry.directory, capture_output=True, text=True, check=False)
            if done.returncode != 0:
                raise RuntimeError(f"the probe {unit} does not compile for {target}:\n{done.stderr[-6000:]}")
            for name in calls_of(obj, tree):
                kind = (
                    artifact_symbols.SUPPORT_RATCHET if name in support[compiler] else artifact_symbols.COMPILER_RATCHET
                )
                found[(f"{PROBE_PREFIX}{target}/{unit}", kind, name)] = 1
    return found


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


def self_test(build: Path, root: Path) -> int:
    """Hold the refusal of a call of the probe with no row, and the bit doors with no call at x86-64 and x86-64-v2.

    The case compiles the unit bits and the planted unit RAW_POPCOUNT_SOURCE at the two levels against an empty set of
    rows.  The planted unit calls the builtin of the count with no door.  At x86-64 that builtin calls __popcountdi2 of
    the support library, and the verdict refuses the call.  At x86-64-v2 it is the instruction popcnt, with no call.
    The unit bits makes no call at the two levels: the popcount door is the SWAR form at x86-64.
    """
    from assay.guard.engines.elf import artifact_symbols

    with tempfile.TemporaryDirectory(prefix="lowering-self-") as scratch:
        planted = Path(scratch) / f"{RAW_POPCOUNT_UNIT}.cpp"
        planted.write_text(RAW_POPCOUNT_SOURCE, encoding="utf-8")
        units = (*unit_sources(root, ("bits",)), (RAW_POPCOUNT_UNIT, planted))
        try:
            found = probe_calls(build, Path(scratch), units, TARGETS[:2])
        except RuntimeError as problem:
            say(str(problem))
            return 1
    raw = (f"{PROBE_PREFIX}x86-64/{RAW_POPCOUNT_UNIT}", artifact_symbols.SUPPORT_RATCHET, "__popcountdi2")
    problems, _ = verdict(found, {})
    cases = (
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
            found = probe_calls(build, Path(scratch), unit_sources(root))
        except RuntimeError as problem:
            say(str(problem))
            return 1
    if is_write:
        return write_rows(root, found)
    problems, notes = verdict(found, held_rows(root))
    for line in (*problems, *notes):
        say(line)
    if problems:
        return 1
    say(f"{len(UNITS)} units for {len(TARGETS)} targets give {len(found)} calls, and each has a row")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

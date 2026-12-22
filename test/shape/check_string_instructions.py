"""Check that no object of a build with a sanitizer holds an inline rep movs or rep stos.

usage: check_string_instructions.py BUILD_DIR SOURCE_ROOT

Claim
    GCC can expand a copy or a fill into rep movs or rep stos, with no call
    of a memory symbol, so the checks of the memory symbols (MemoryProfile of
    foundation/core/MemoryForms.h) do not run.  For a copy or a clear of a whole
    struct, GCC puts a check of the range before it under ThreadSanitizer.
    For a call of memcpy or memset that it expands, it puts none, and
    ThreadSanitizer reports no race through such an instruction.  The two
    forms give the same instruction, so the claim refuses each one.  In a
    build with a sanitizer each such site is a call of the symbol.  The
    patch 0017 of utils/toolchain/gcc/patches keeps each call a call, and the
    flag -mstringop-strategy=libcall (CMakeLists.txt) does it for a whole
    struct.  So each object of the build that compiles with a sanitizer holds
    no such instruction.

Objects
    The compile database of the build names each object.  The check reads
    each object that exists and whose command names a sanitizer.  A target of
    the Release code (crucible_release_code_target of cmake/CodeFlags.cmake)
    has only the trap checks, so it is no such object.  The object of
    test/shape/string_instructions.cpp is the control: it holds the
    instruction in an asm statement, and the check must find it.  The object
    of src/foundation/os/Memory.cpp must be one of the objects, so the check
    cannot pass on a build that it does not read.

Search
    The bytes of each code section go through a search for the encoding: the
    prefix F3, an optional REX prefix, and the opcode A4, A5, AA or AB.  The
    same bytes can stand inside another instruction, so objdump then reads
    each section with a match, and only an instruction of its text counts.

Verdict
    Exit 0 when the claim holds, with the count of the objects that the check
    read.  Exit 1 when an object holds such an instruction or does not read,
    or when the control holds none, and 2 on a usage error.  Complexity:
    linear in the bytes of the code sections, and one run of objdump for each
    object with a match.
"""

from __future__ import annotations

import argparse
import re
import subprocess
import sys
from collections.abc import Iterable, Sequence
from concurrent.futures import ProcessPoolExecutor
from dataclasses import dataclass
from pathlib import Path

CONTROL_SOURCE = "test/shape/string_instructions.cpp"
SYMBOL_SOURCE = "src/foundation/os/Memory.cpp"
SANITIZER_WORD = "-fsanitize="
TRAP_WORD = "-fsanitize-trap"
# rep movsb, rep movs with an operand size, rep stosb and rep stos with an operand size (the search).
ENCODING = re.compile(rb"\xf3[\x40-\x4f]?[\xa4\xa5\xaa\xab]")
INSTRUCTION = re.compile(r"\brepz?\s+(?:rex\S*\s+)?(?:movs|stos)")
SECTION_LINE = re.compile(r"^Disassembly of section (\S+):$")
# The most objects that a refusal names, the processes of the search, and the objects of one step of a process.
MOST_NAMED = 20
WORKERS = 8
CHUNK = 16


def is_sanitized(words: Iterable[str]) -> bool:
    """Return True when a compile command names a sanitizer with a runtime, and not only the trap checks."""
    held = tuple(words)
    return any(word.startswith(SANITIZER_WORD) for word in held) and not any(
        word.startswith(TRAP_WORD) for word in held
    )


def matched_sections(path: str) -> list[str]:
    """Return the name of each code section of an object that holds the bytes of the encoding (the search)."""
    from assay.readers import elf

    with elf.mapped(path) as member:
        return [
            section.name
            for section in member.sections()
            if section.is_code and ENCODING.search(member.data(section)) is not None
        ]


@dataclass(frozen=True, slots=True)
class Scan:
    """The scan of one object: a line for each string instruction, and the reason when the object does not read."""

    instructions: tuple[str, ...] = ()
    refusal: str = ""


def scan_object(path: str) -> Scan:
    """Return the scan of an object, with the section and the text of each rep movs and rep stos (the search)."""
    from assay.readers import elf

    try:
        sections = matched_sections(path)
    except (elf.ElfError, OSError) as problem:
        return Scan(refusal=str(problem))
    if not sections:
        return Scan()
    words = [word for name in dict.fromkeys(sections) for word in ("-j", name)]
    shown = subprocess.run(
        ["objdump", "-d", "--no-show-raw-insn", *words, path], capture_output=True, text=True, check=False
    )
    if shown.returncode != 0:
        return Scan(refusal=f"objdump does not read it: {shown.stderr.strip()}")
    found: list[str] = []
    section = ""
    for line in shown.stdout.splitlines():
        head = SECTION_LINE.match(line)
        if head is not None:
            section = head.group(1)
        elif INSTRUCTION.search(line) is not None:
            found.append(f"{section}: {' '.join(line.split())}")
    return Scan(instructions=tuple(found))


def sanitized_objects(build: Path) -> dict[str, str]:
    """Return the source of each object of the build that exists and compiles with a sanitizer, by its path."""
    from assay.readers import compdb

    return {
        entry.output: entry.file
        for entry in compdb.entries(build)
        if entry.output is not None and is_sanitized(entry.argv()) and Path(entry.output).exists()
    }


def check_objects(build: Path, root: Path) -> tuple[int, list[str]]:
    """Return the count of the objects under the claim, and each problem of the build (the claim, the objects)."""
    sources = sanitized_objects(build)
    paths = list(sources)
    with ProcessPoolExecutor(WORKERS) as pool:
        found = dict(zip(paths, pool.map(scan_object, paths, chunksize=CHUNK), strict=True))
    control = str(root / CONTROL_SOURCE)
    problems = [f"{path} does not read: {scan.refusal}" for path, scan in sorted(found.items()) if scan.refusal]
    if not any(scan.instructions for path, scan in found.items() if sources[path] == control):
        problems.append(f"the object of the control {CONTROL_SOURCE} holds no rep movs, so the search reads nothing")
    if str(root / SYMBOL_SOURCE) not in sources.values():
        problems.append(f"the build has no object of {SYMBOL_SOURCE} with a sanitizer, so the check reads no base")
    held = {path: scan.instructions for path, scan in found.items() if scan.instructions and sources[path] != control}
    for path, lines in sorted(held.items())[:MOST_NAMED]:
        problems.append(f"{path} holds {len(lines)} inline string instructions, such as {lines[0]}")
    if held:
        problems.append(
            f"{len(held)} objects hold an inline rep movs or rep stos, which no sanitizer sees: compile them with "
            "-mstringop-strategy=libcall (CMakeLists.txt)"
        )
    return len(paths) - sum(source == control for source in sources.values()), problems


def main(arguments: Sequence[str]) -> int:
    """Check the objects of a build, and print the verdict."""
    parser = argparse.ArgumentParser(prog="check_string_instructions.py")
    parser.add_argument("build", type=Path)
    parser.add_argument("root", type=Path)
    try:
        options = parser.parse_args(arguments)
    except SystemExit:
        return 2
    build, root = options.build.resolve(), options.root.resolve()
    sys.path.insert(0, str(root / "utils"))
    count, problems = check_objects(build, root)
    for problem in problems:
        print(f"check_string_instructions: {problem}")
    if problems:
        return 1
    print(f"check_string_instructions: none of the {count} objects with a sanitizer holds a rep movs or a rep stos.")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

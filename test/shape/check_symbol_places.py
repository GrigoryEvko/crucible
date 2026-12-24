"""Compile the C symbols of memory, and check the place of each symbol in its page and of each block of a copy.

usage: check_symbol_places.py BUILD_DIR SOURCE_ROOT

Claim
    A core fetches a path of code slower when the path runs over the end of a
    page.  The bench of record measures a compare of 16 bytes at 2.2 ns inside
    a page and at 2.6 ns over its end, with the same instructions
    (bench/bench_memory.cpp).  The link order places a symbol, so a change of
    other code moves the cost of a short call.  Each symbol of PLACED then
    starts a section, and the alignment of that section is a power of two from
    the end of the symbol to the size of a page.  So the symbol cannot run over
    the end of a page.  PLACED holds each C symbol of the unit, also one that
    GCC can merge with a different one: a change of an attribute can end such
    a merge, and the symbol then has a body of its own.

    A copy jumps to the block of its size class.  At BLOCK_LEVEL each jump
    inside a body of COPIES goes to a multiple of BLOCK_BYTES, so no block of
    at most BLOCK_BYTES runs over the end of a cache line (CRUCIBLE_COPY_PLACES
    of the source, which gives the times).  A symbol starts its section, so the
    place in the symbol is the place in the cache line.

Compile
    The check compiles src/foundation/os/Memory.cpp with its own command of the
    compile database of the build at each level of LEVELS, because the size of
    each symbol changes with the level (compile_at of
    test/shape/check_store_fences.py).  Only a release build registers the
    check: a symbol of a debug build is larger than its alignment, and its
    speed has no claim.

Verdict
    Exit 0 when the claim holds at each level.  Exit 1 when a symbol is not in
    the object, can run over the end of a page, or does not start its section,
    when a copy has no jump or a jump to a different place, or when the source
    does not compile, and 2 on a usage error.  Complexity: one compile for each
    level, one disassembly at BLOCK_LEVEL, and linear in the symbols and in the
    instructions of the object.
"""

from __future__ import annotations

import argparse
import sys
import tempfile
from pathlib import Path

SOURCE = "src/foundation/os/Memory.cpp"
# The C symbols of memory, and the bodies of the typed entries (foundation/core/MemoryCalls.h).  In a release build
# memmove is a second name of memcpy, in the section of memcpy.
PLACED = (
    *("memcpy", "memmove", "memset", "memcmp"),
    *("copy_apart_by_fact_out_", "copy_apart_through_caches_out_", "copy_apart_past_caches_out_"),
    *("copy_apart_unfenced_out_", "move_bytes_out_", "compare_bytes_out_", "equate_bytes_out_"),
    *("fill_bytes_out_", "fill_past_caches_out_", "fill_unfenced_out_", "fill_words_out_"),
)
PAGE_BYTES = 4096
# The copies whose blocks have a place.  memmove is a second name of memcpy, so the disassembly names memcpy only.
COPIES = tuple(name for name in PLACED if name == "memcpy" or name.startswith(("copy_", "move_")))
BLOCK_LEVEL = "x86-64-v4"
BLOCK_BYTES = 32


def is_in_one_page(alignment: int, size: int) -> bool:
    """Return True when a symbol of a size at the start of a section with an alignment is whole in one page."""
    is_power = alignment > 0 and alignment & (alignment - 1) == 0
    return is_power and size <= alignment <= PAGE_BYTES


def is_symbol_of(symbol: str, name: str) -> bool:
    """Return True for the C symbol of a name, and for the mangled symbol of a function with that name in a namespace."""
    return symbol == name or f"{len(name)}{name}E" in symbol


def jump_places(function) -> list[int]:
    """Return the place in its section of each jump target inside a function.

    A jump with a relocation goes to a different section, so it has no place here.  Complexity: linear in the
    instructions.
    """
    from assay.readers import objdump

    return [
        operand.address
        for instruction in function.instructions
        if instruction.mnemonic.startswith("j") and instruction.relocation is None
        for operand in instruction.operands
        if isinstance(operand, objdump.Target)
    ]


def check_blocks(obj: Path, level: str) -> list[str]:
    """Return each copy of an object with no jump, and each one with a jump to a wrong place (the claim)."""
    from assay.readers import objdump

    functions = objdump.functions(obj)
    problems: list[str] = []
    for name in COPIES:
        function = next((function for function in functions if is_symbol_of(function.symbol, name)), None)
        places = [] if function is None else jump_places(function)
        wrong = sorted({place for place in places if place % BLOCK_BYTES != 0})
        if not places:
            problems.append(f"{level}: the check finds no jump in {name}, so it reads nothing")
        elif wrong:
            problems.append(
                f"{level}: {name} jumps to the byte {wrong[0]}, which is no multiple of {BLOCK_BYTES}.  Give it "
                f"CRUCIBLE_COPY_PLACES in {SOURCE}"
            )
    return problems


def check_level(build: Path, level: str) -> list[str]:
    """Return each problem of the symbols at one level (the claim)."""
    import check_store_fences as fences
    from assay.readers import elf

    with tempfile.TemporaryDirectory(prefix="symbol-places-") as scratch:
        obj = Path(scratch) / "unit.o"
        fences.compile_at(build, SOURCE, level, obj)
        member = elf.members(obj)[0]
        sections = member.sections()
        functions = [symbol for symbol in member.symbols() if symbol.is_defined and symbol.is_function]
        problems = check_blocks(obj, level) if level == BLOCK_LEVEL else []
    for name in PLACED:
        # The fill of words has a body for each width of a word, so one name can have more than one symbol.
        bodies = [symbol for symbol in functions if is_symbol_of(symbol.name, name) and symbol.size != 0]
        if not bodies:
            problems.append(f"{level}: the object holds no body of {name}")
        for symbol in bodies:
            alignment = sections[symbol.section].alignment
            if symbol.value != 0:
                problems.append(
                    f"{level}: {symbol.name} starts at the byte {symbol.value} of its section, and not at its start"
                )
            elif not is_in_one_page(alignment, symbol.size):
                problems.append(
                    f"{level}: {symbol.name} has {symbol.size} bytes at an alignment of {alignment}, so it can run "
                    f"over the end of a page.  Give it an alignment of the next power of two in {SOURCE}"
                )
    return problems


def main(arguments: list[str]) -> int:
    """Check the symbols at each level, and print the verdict."""
    parser = argparse.ArgumentParser(prog="check_symbol_places.py")
    parser.add_argument("build", type=Path)
    parser.add_argument("root", type=Path)
    try:
        options = parser.parse_args(arguments)
    except SystemExit:
        return 2
    build, root = options.build.resolve(), options.root.resolve()
    sys.path.insert(0, str(root / "utils"))
    sys.path.insert(0, str(root / "test" / "shape"))
    import check_store_fences as fences

    try:
        problems = [problem for level in fences.LEVELS for problem in check_level(build, level)]
    except RuntimeError as problem:
        problems = [str(problem)]
    for problem in problems:
        print(f"check_symbol_places: {problem}")
    if problems:
        return 1
    print(
        f"check_symbol_places: {len(PLACED)} symbols are whole in one page at {len(fences.LEVELS)} levels, and the "
        f"blocks of {len(COPIES)} copies start at a multiple of {BLOCK_BYTES} at {BLOCK_LEVEL}."
    )
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

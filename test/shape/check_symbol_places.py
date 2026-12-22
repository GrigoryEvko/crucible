"""Compile the C symbols of memory, and check that each one stands whole in one page of code at each link order.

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
    or when the source does not compile, and 2 on a usage error.  Complexity:
    one compile for each level, and linear in the symbols of the object.
"""

from __future__ import annotations

import argparse
import sys
import tempfile
from pathlib import Path

SOURCE = "src/foundation/os/Memory.cpp"
# The C symbols of memory, and the bodies of the typed entries (foundation/core/MemoryBodies.h).  In a release build
# memmove is a second name of memcpy, in the section of memcpy.
PLACED = (
    *("memcpy", "memmove", "memset", "memcmp"),
    *("copy_apart_by_fact_out_", "copy_apart_through_caches_out_", "copy_apart_past_caches_out_"),
    *("copy_apart_unfenced_out_", "move_bytes_out_", "compare_bytes_out_"),
    *("fill_bytes_out_", "fill_past_caches_out_", "fill_unfenced_out_"),
)
PAGE_BYTES = 4096


def is_in_one_page(alignment: int, size: int) -> bool:
    """Return True when a symbol of a size at the start of a section with an alignment is whole in one page."""
    is_power = alignment > 0 and alignment & (alignment - 1) == 0
    return is_power and size <= alignment <= PAGE_BYTES


def is_symbol_of(symbol: str, name: str) -> bool:
    """Return True for the C symbol of a name, and for the mangled symbol of a function with that name in a namespace."""
    return symbol == name or f"{len(name)}{name}E" in symbol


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
    problems: list[str] = []
    for name in PLACED:
        symbol = next((symbol for symbol in functions if is_symbol_of(symbol.name, name)), None)
        if symbol is None or symbol.size == 0:
            problems.append(f"{level}: the object holds no body of {name}")
            continue
        alignment = sections[symbol.section].alignment
        if symbol.value != 0:
            problems.append(f"{level}: {name} starts at the byte {symbol.value} of its section, and not at its start")
        elif not is_in_one_page(alignment, symbol.size):
            problems.append(
                f"{level}: {name} has {symbol.size} bytes at an alignment of {alignment}, so it can run over the end "
                f"of a page.  Give it an alignment of the next power of two in {SOURCE}"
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
    print(f"check_symbol_places: {len(PLACED)} symbols are whole in one page at {len(fences.LEVELS)} levels.")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

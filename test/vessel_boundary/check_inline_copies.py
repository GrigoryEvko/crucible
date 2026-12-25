"""Refuse an inline function whose two copies in a vessel link can unwind in two ways.

usage: check_inline_copies.py BUILD_DIR SOURCE_ROOT [--self-test]

The boundary
    A unit of the vessel that includes the headers of PyTorch compiles with
    exceptions, because PyTorch raises through its API, and each other unit
    compiles with no exceptions, such as the units of the archives of the
    base.  A vessel object and a member of an archive can each hold a copy of
    one inline function, and a link keeps one of the two copies.  A raise from
    PyTorch that passes through the copy with no exceptions runs no cleanup of
    that copy.  The check reads each object of the vessel targets, and an
    object with no exceptions holds no exception table, so it adds no refusal.
Refusals
    The check reads each object of VESSEL_OBJECTS and each member of the
    archives of the libraries of the root CMakeLists.txt (root_archives() of
    assay.readers.compdb), and it refuses:
    - a weak function with a copy on each side, when a copy has an exception
      table with a call-site entry, a landing pad that runs a cleanup.  Give
      the function noexcept, or move its raise path out of the inline code
    - a weak function of libstdc++, of the namespace std or __gnu_cxx, with a
      copy on each side: its inline code changes with the flags of a unit.
    The table of a noexcept function with no call-site entry ends the process
    on a raise and runs no cleanup, so the check accepts it.
Exception tables
    With -ffunction-sections, GCC puts the exception table of a function into
    the section .gcc_except_table.NAME.  The table starts with the encoding of
    the landing pad start and its value, the encoding of the type table and
    its offset, the encoding of the call sites, and the length of the call
    site table in ULEB128 (call_site_length).
Self-test
    The check compiles a unit with exceptions and a unit with no exceptions
    with the compiler of the build.  Each holds a copy of an inline function
    with a cleanup, a copy of a noexcept inline function, and copies of a
    function of libstdc++.  It must refuse the first and the third, and
    accept the second.

Complexity: linear in the sections and the symbols of the objects and the
members, with one run of c++filt.
"""

from __future__ import annotations

import subprocess
import sys
import tempfile
from collections.abc import Iterable, Sequence
from pathlib import Path

VESSEL_OBJECTS = "vessel/torch/CMakeFiles"
TABLE_PREFIX = ".gcc_except_table."
OMITTED = 0xFF
LIBRARY_NAMESPACES = ("std::", "__gnu_cxx::")
SELF_TEST_FLAG = "--self-test"
ADVICE = "give the function noexcept, or move its raise path out of the inline code"
PROBE = """\
#include <vector>
struct Holder {
    ~Holder();
};
void external_call();
inline void probe_with_cleanup() {
    Holder held;
    external_call();
}
inline void probe_with_no_cleanup() noexcept { external_call(); }
int probe_entry_TAG() {
    probe_with_cleanup();
    probe_with_no_cleanup();
    std::vector<int> values;
    values.push_back(1);
    return values.front();
}
"""


def read_uleb128(data: bytes, offset: int) -> tuple[int, int]:
    """Return the value of the ULEB128 number at offset, and the offset after it.

    Raises:
        ValueError: If the number runs past the end of data
    """
    value = 0
    shift = 0
    while offset < len(data):
        byte = data[offset]
        offset += 1
        value |= (byte & 0x7F) << shift
        if byte < 0x80:
            return value, offset
        shift += 7
    raise ValueError("an exception table ends inside a ULEB128 number")


def encoded_size(encoding: int) -> int:
    """Return the bytes of a pointer of a DWARF encoding with a fixed size, the low four bits of the encoding.

    Raises:
        ValueError: If the encoding has no fixed size
    """
    sizes = {0x00: 8, 0x02: 2, 0x03: 4, 0x04: 8, 0x0A: 2, 0x0B: 4, 0x0C: 8}
    if encoding & 0x0F not in sizes:
        raise ValueError(f"the encoding {encoding:#x} of a landing pad start has no fixed size")
    return sizes[encoding & 0x0F]


def call_site_length(table: bytes) -> int:
    """Return the length of the call site table of an exception table (the module text, Exception tables).

    Raises:
        ValueError: If the table is cut
    """
    if len(table) < 2:
        raise ValueError("an exception table holds fewer than two bytes")
    offset = 1
    if table[0] != OMITTED:
        offset += encoded_size(table[0])
    type_encoding = table[offset]
    offset += 1
    if type_encoding != OMITTED:
        _, offset = read_uleb128(table, offset)
    offset += 1
    length, _ = read_uleb128(table, offset)
    return length


def copies(paths: Iterable[Path]) -> tuple[set[str], set[str]]:
    """Return the weak functions that the objects define, and those of them with a cleanup in their table.

    Args:
        paths: The objects or the archives to read

    Returns:
        The names of the weak functions, and the names of those whose table holds a call-site entry
    """
    from assay.readers import elf

    functions: set[str] = set()
    with_cleanup: set[str] = set()
    for path in paths:
        for member in elf.members(path):
            for symbol in member.symbols():
                if symbol.is_defined and symbol.is_weak and symbol.is_function:
                    functions.add(symbol.name)
            for section in member.sections():
                if section.name.startswith(TABLE_PREFIX) and call_site_length(member.data(section)) > 0:
                    with_cleanup.add(section.name.removeprefix(TABLE_PREFIX))
    return functions, with_cleanup


def demangled(names: Sequence[str]) -> list[str]:
    """Return the demangled form of each name, in the same order, with one run of c++filt."""
    if not names:
        return []
    done = subprocess.run(["c++filt"], input="\n".join(names), capture_output=True, text=True, check=True)
    return done.stdout.splitlines()


def refusals(vessel: Sequence[Path], base: Sequence[Path]) -> list[str]:
    """Return a line for each weak function of both sides that can unwind in two ways (the module text, Refusals).

    Args:
        vessel: The objects of the vessel units
        base: The archives of the base

    Returns:
        A line for each refusal, empty when each shared copy unwinds alike
    """
    vessel_functions, vessel_cleanups = copies(vessel)
    base_functions, base_cleanups = copies(base)
    shared = sorted(vessel_functions & base_functions)
    found: list[str] = []
    for name, text in zip(shared, demangled(shared), strict=True):
        if name in vessel_cleanups or name in base_cleanups:
            found.append(f"{text}: a copy runs a cleanup on a raise, and a copy with no exceptions skips it.  {ADVICE}")
        elif text.startswith(LIBRARY_NAMESPACES):
            found.append(
                f"{text}: a function of libstdc++ has a copy on each side, and its inline code changes with "
                "the flags of a unit.  Use a type or a door of the base in its place"
            )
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


def self_test(build: Path) -> int:
    """Compile the probe with and with no exceptions, and confirm that the check refuses only the expected copies.

    Returns:
        0 when the check refuses the cleanup and the copy of libstdc++ and accepts the noexcept copy, and 1 otherwise
    """
    compiler = compiler_of(build)
    with tempfile.TemporaryDirectory(prefix="inline-copies-") as scratch:
        objects = []
        for side, flag in (("vessel", "-fexceptions"), ("base", "-fno-exceptions")):
            source = Path(scratch, f"{side}.cpp")
            source.write_text(PROBE.replace("TAG", side))
            obj = Path(scratch, f"{side}.o")
            command = [compiler, "-std=c++26", "-O0", "-ffunction-sections", flag, "-c", str(source), "-o", str(obj)]
            subprocess.run(command, check=True)
            objects.append(obj)
        found = refusals([objects[0]], [objects[1]])
    has_cleanup = any(line.startswith("probe_with_cleanup()") for line in found)
    has_noexcept = any(line.startswith("probe_with_no_cleanup()") for line in found)
    has_library = any(line.startswith("std::vector<int") for line in found)
    if not has_cleanup or has_noexcept or not has_library:
        print(
            f"check_inline_copies: the self-test read cleanup={has_cleanup}, noexcept={has_noexcept} and "
            f"library={has_library}, and it needs True, False and True",
            file=sys.stderr,
        )
        return 1
    print("check_inline_copies: the self-test refuses the cleanup and the copy of libstdc++, and accepts noexcept")
    return 0


def main(arguments: Sequence[str]) -> int:
    """Run the check or its self-test.

    Args:
        arguments: BUILD_DIR SOURCE_ROOT, and --self-test for the self-test

    Returns:
        0 when each shared copy unwinds alike, 1 for a refusal, and 2 for a wrong call
    """
    is_self_test = SELF_TEST_FLAG in arguments
    paths = [word for word in arguments if word != SELF_TEST_FLAG]
    if len(paths) != 2:
        print(__doc__.splitlines()[2], file=sys.stderr)
        return 2
    build, root = Path(paths[0]).resolve(), Path(paths[1]).resolve()
    sys.path.insert(0, str(root / "utils"))
    if is_self_test:
        return self_test(build)
    from assay.readers import compdb

    vessel = sorted(build.joinpath(VESSEL_OBJECTS).rglob("*.o"))
    base = compdb.root_archives(build, compdb.entries(build))
    if not vessel or not base:
        print(
            f"check_inline_copies: the build holds {len(vessel)} vessel objects and {len(base)} archives of the base: "
            "build the vessel targets first",
            file=sys.stderr,
        )
        return 2
    found = refusals(vessel, base)
    for line in found:
        print(f"check_inline_copies: {line}", file=sys.stderr)
    if found:
        return 1
    print(
        f"check_inline_copies: the {len(vessel)} vessel objects and {len(base)} archives share no copy that unwinds "
        "in two ways"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

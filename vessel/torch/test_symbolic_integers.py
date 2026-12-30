#!/usr/bin/env python3
"""The record of a symbolic integer reads its word, with no optional in the frame.

An operator takes each size, each stride and each offset as a c10::SymInt, and the
record kernels read each one of each recorded op.  A SymInt of a common integer is the
integer itself.  c10::SymInt::maybe_as_int gives it as an optional, and GCC copies the
optional through the frame: a store of the word, a store of the flag, and a load of 16
bytes over both, which waits until the stores are in the cache.  That is about 12 cycles
for each copy, and each element of a list of sizes had two copies.

The test reads the machine code of each record_argument of a SymInt, and of a list of
them, in libcrucible_dispatch.so.  Each one must hold no vector register, because only a
copy of an object through the frame takes one there.

Usage:
    python test_symbolic_integers.py

Exit 0 when no such function holds a vector register, 1 otherwise.
"""

from __future__ import annotations

import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

# A caller starts this file by its path, so the vessel directory is not always
# on the import path.
sys.path.insert(0, str(Path(__file__).resolve().parent))

from crucible_native import (  # noqa: E402
    DISPATCH_LIBRARY,
    VESSEL_BUILD,
    checked_lib_path,
)

# The end of the template arguments of record_argument for a SymInt and for a list of them.
READERS = re.compile(r"record_argument<.*, (?:c10::SymInt|c10::ArrayRef<c10::SymInt> ?)>\(")
VECTOR_REGISTER = re.compile(r"%[xyz]mm\d+")
# The runs of objdump at one time, one for each function.
READERS_AT_ONCE = 8


def readers_of(library: str) -> dict[str, tuple[int, int]]:
    """Give the first address and the size of each function of the library that READERS names.

    Complexity: linear in the count of the symbols of the library.

    Raises:
        RuntimeError: If nm fails
    """
    run = subprocess.run(["nm", "-C", "-S", "--defined-only", library], capture_output=True, text=True, check=False)
    if run.returncode != 0:
        raise RuntimeError(f"nm gave the status {run.returncode} for {library}: {run.stderr.strip()}")
    found = {}
    for line in run.stdout.splitlines():
        parts = line.split(" ", 3)
        if len(parts) == 4 and READERS.search(parts[3]):
            found[parts[3]] = (int(parts[0], 16), int(parts[1], 16))
    return found


def vector_instructions(library: str, first: int, size: int) -> list[str]:
    """Give each instruction with a vector register in the size bytes from the address first.

    Raises:
        RuntimeError: If objdump fails or gives no instruction, which means that it cannot read the library
    """
    command = ["objdump", "-d", "--no-show-raw-insn", f"--start-address={first}", f"--stop-address={first + size}", library]
    run = subprocess.run(command, capture_output=True, text=True, check=False)
    instructions = [line for line in run.stdout.splitlines() if re.match(r"\s*[0-9a-f]+:\t", line)]
    if run.returncode != 0 or not instructions:
        raise RuntimeError(f"objdump gave the status {run.returncode} and no code for {library}: {run.stderr.strip()}")
    return [line.strip() for line in instructions if VECTOR_REGISTER.search(line)]


def main() -> int:
    """Print each reader of a SymInt with a vector register, and give 1 if the library holds one."""
    library = checked_lib_path(DISPATCH_LIBRARY, None, VESSEL_BUILD)
    readers = readers_of(library)
    if not readers:
        print(f"FAIL: {library} holds no record_argument of a c10::SymInt, so this test reads nothing.  Give READERS the "
              f"name that the record kernels use.")
        return 1
    names = sorted(readers)
    with ThreadPoolExecutor(READERS_AT_ONCE) as pool:
        copies = list(pool.map(lambda name: vector_instructions(library, *readers[name]), names))
    red = 0
    for name, found in zip(names, copies, strict=True):
        if found:
            red += 1
            print(f"FAIL: {name} copies an object through the frame: {found[0]}.  Read the word of the SymInt with "
                  f"as_int_unchecked (with_number of record_kernel.h).")
    if red:
        return 1
    print(f"PASS: {len(readers)} readers of a SymInt hold no vector register")
    return 0


if __name__ == "__main__":
    sys.exit(main())

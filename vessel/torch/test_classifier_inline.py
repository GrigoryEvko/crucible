#!/usr/bin/env python3
"""The dispatch library holds no out-of-line copy of the tensor classifier.

The record path calls mint_supported_tensor for each tensor of each recorded
op, and the mint calls classify_tensor, kind_of_storage and, through the
fill, SupportedTensor::data_address (tensor_kind.h).  Each one is always
inline.  An out-of-line copy means that a kernel calls it, and then each
tensor pays a call and a Result in memory.  On mlp_infer that cost was a
few microseconds of each step of the COMPILED arm.

The test reads the defined symbols of libcrucible_dispatch.so with nm and
fails for each symbol whose demangled name starts with one of the four names.
A clone of GCC, such as .isra or .part, has the same start, so it fails too.

Usage:
    python test_classifier_inline.py

Exit 0 when the library holds no such symbol, 1 otherwise.
"""

from __future__ import annotations

import subprocess
import sys
from pathlib import Path

# A caller starts this file by its path, so the vessel directory is not always
# on the import path.
sys.path.insert(0, str(Path(__file__).resolve().parent))

from crucible_native import (  # noqa: E402
    DISPATCH_LIBRARY,
    VESSEL_BUILD,
    checked_lib_path,
)

# The start of the demangled name of each function that must not have a copy
# of its own in the library.
INLINE_FUNCTIONS = (
    "crucible::vessel::mint_supported_tensor(",
    "crucible::vessel::classify_tensor(",
    "crucible::vessel::kind_of_storage(",
    "crucible::vessel::SupportedTensor::data_address(",
)


def out_of_line_copies(library: str) -> list[str]:
    """Give each defined symbol of the library that is a copy of a function of INLINE_FUNCTIONS.

    Complexity: linear in the count of the symbols of the library.

    Raises:
        RuntimeError: If nm fails or gives no symbol, which means that it cannot read the library
    """
    run = subprocess.run(["nm", "-C", "--defined-only", library], capture_output=True, text=True, check=False)
    if run.returncode != 0 or not run.stdout.strip():
        raise RuntimeError(f"nm gave the status {run.returncode} and no symbol for {library}: {run.stderr.strip()}")
    copies = []
    for line in run.stdout.splitlines():
        parts = line.split(" ", 2)
        if len(parts) == 3 and parts[2].startswith(INLINE_FUNCTIONS):
            copies.append(parts[2])
    return copies


def main() -> int:
    """Print each out-of-line copy, and give 1 if the library holds one."""
    library = checked_lib_path(DISPATCH_LIBRARY, None, VESSEL_BUILD)
    copies = out_of_line_copies(library)
    for copy in copies:
        print(f"FAIL: {library} holds an out-of-line copy of {copy}.  Mark the function CRUCIBLE_INLINE, so that "
              f"each record kernel inlines it.")
    if copies:
        return 1
    print(f"PASS: {library} holds no out-of-line copy of {len(INLINE_FUNCTIONS)} functions of the classifier")
    return 0


if __name__ == "__main__":
    sys.exit(main())

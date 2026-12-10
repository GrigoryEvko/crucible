#!/usr/bin/env python3
"""The bulk read of the schema tables gives each entry in one call, and each name stays valid.

crucible_dispatch_schema_entries writes the count of the entries of the two
schema tables of the process.  It writes each entry only when the capacity of
the array of the caller holds them all, and it writes no element past the
end.  The name of an entry points into the table, so the check registers more
names after the read, which moves the entries of the table, and then reads
each old name again through its old pointer.

The checks run in a child process, so that a defect that ends the process
ends only the child:

    bulk      a null count and a null array with a capacity above 0 are
              refused.  A capacity of 0 and a short capacity give the count
              and write no element.  A call on a thread that does not hold
              the Vigil of the handle gives WRONG_THREAD and writes nothing,
              because only the holder writes the tables.  The capacity of
              the count writes each
              entry and no element past it.  After 300 more names, each old
              name reads as before through its old pointer, and
              _DispatchLib.schema_entries gives the old and the new names

Usage:
    python test_schema_entries.py

Exit 0 when each check passes, 1 otherwise.
"""

from __future__ import annotations

import os
import subprocess
import sys
from pathlib import Path

# A caller starts this file by its path, so the vessel directory is not always
# on the import path.
VESSEL_DIRECTORY = Path(__file__).resolve().parent

# The most seconds of the child.
CHILD_SECONDS = 600

BULK = """
import ctypes
import sys
import threading
sys.path.insert(0, sys.argv[1])
import torch
torch.set_num_threads(1)
torch.set_num_interop_threads(1)
from crucible_native import CrucibleNative, CrucibleSchemaEntry, HandleStatus

# A hash that no entry has, which marks an element that the entry did not write.
UNWRITTEN = 7

def marked_array(length):
    entries = (CrucibleSchemaEntry * length)()
    for entry in entries:
        entry.hash = UNWRITTEN
    return entries

with CrucibleNative() as ctx:
    torch.relu(torch.ones(4) * 2.0)
    handle = ctx._handle
    library = ctx._dispatch._lib

    def bulk(out, capacity, count):
        return library.crucible_dispatch_schema_entries(handle, out, capacity, count)

    count = ctypes.c_uint32(0)
    print(f"a null count is refused: {bulk(None, 0, None) == HandleStatus.REFUSED}", flush=True)
    print(f"a null array with a capacity is refused: {bulk(None, 1, ctypes.byref(count)) == HandleStatus.REFUSED}",
          flush=True)
    status = bulk(None, 0, ctypes.byref(count))
    total = count.value
    print(f"a capacity of 0 gives the count: {status == HandleStatus.REFUSED and total > 0}", flush=True)

    short = marked_array(total + 1)
    count.value = 0
    status = bulk(short, total - 1, ctypes.byref(count))
    is_untouched = all(entry.hash == UNWRITTEN for entry in short)
    print(f"a short capacity writes no element: {status == HandleStatus.REFUSED and count.value == total and is_untouched}",
          flush=True)

    other = {}

    def read_on_another_thread():
        entries = marked_array(total + 1)
        other_count = ctypes.c_uint32(UNWRITTEN)
        other["status"] = bulk(entries, total + 1, ctypes.byref(other_count))
        other["untouched"] = other_count.value == UNWRITTEN and all(entry.hash == UNWRITTEN for entry in entries)

    thread = threading.Thread(target=read_on_another_thread)
    thread.start()
    thread.join()
    print(f"another thread gets WRONG_THREAD and no write: "
          f"{other['status'] == HandleStatus.WRONG_THREAD and other['untouched']}", flush=True)

    entries = marked_array(total + 1)
    status = bulk(entries, total, ctypes.byref(count))
    is_written = all(entry.hash != UNWRITTEN and entry.name for entry in entries[:total])
    print(f"the capacity of the count writes each entry: {status == HandleStatus.LIVE and is_written}", flush=True)
    print(f"no element past the end: {entries[total].hash == UNWRITTEN}", flush=True)
    names = [entry.name for entry in entries[:total]]

    vessel = ctx._vessel._lib
    code = ctypes.c_uint32(0)
    added = [f"crucible::test_late_{index}".encode() for index in range(300)]
    for name in added:
        vessel.crucible_register_schema_name(ctx._handle, vessel.crucible_hash_string(name), name, ctypes.byref(code))
    print(f"each old name reads again: {[entry.name for entry in entries[:total]] == names}", flush=True)
    read = {name.encode() for _, name in ctx._dispatch.schema_entries(handle)}
    print(f"the wrapper gives the old and the new names: {set(names) <= read and set(added) <= read}", flush=True)
print("the child ended", flush=True)
"""


def run_child(code: str) -> subprocess.CompletedProcess[str] | None:
    """Run CODE in a child interpreter with the vessel directory, and give its result, or None after a timeout."""
    try:
        return subprocess.run([sys.executable, "-E", "-B", "-c", code, str(VESSEL_DIRECTORY)],
                              env=dict(os.environ), capture_output=True, text=True, timeout=CHILD_SECONDS,
                              check=False)
    except subprocess.TimeoutExpired:
        return None


def main() -> int:
    """Run the check and report."""
    problems: list[str] = []
    child = run_child(BULK)
    if child is None:
        problems.append(f"bulk: the child did not end in {CHILD_SECONDS} s")
    else:
        if child.returncode != 0:
            problems.append(f"bulk: the child ends with {child.returncode}: {child.stderr[-2000:]!r}")
        for marker in ("a null count is refused: True", "a null array with a capacity is refused: True",
                       "a capacity of 0 gives the count: True", "a short capacity writes no element: True",
                       "another thread gets WRONG_THREAD and no write: True",
                       "the capacity of the count writes each entry: True", "no element past the end: True",
                       "each old name reads again: True", "the wrapper gives the old and the new names: True",
                       "the child ended"):
            if marker not in child.stdout:
                problems.append(f"bulk: the child does not print {marker!r}: {child.stdout!r}")
    for line in problems:
        print(f"  FAIL: {line}")
    if problems:
        return 1
    print("test_schema_entries: each check passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())

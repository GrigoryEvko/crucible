"""probe_memory_peak — read the memory of the work of a cell from outside, beside the values that the cell prints.

usage: probe_memory_peak.py PROGRAM RUNS CELL...

The probe starts `PROGRAM --work CELL` and reads /proc/PID/smaps_rollup as fast as it can.  It prints one line for each
run: the values of the cell, the first small readings of the memory (the base), the most memory that a reading saw, the
most threads, and VmHWM.  The environment of the work holds only the names that the program itself would give.

The cell takes the memory from before its first block off its values, and the probe does not.  That part holds the array
of the slots, about 17 MiB for the small sizes and 4 MiB for the other ones, so take it off `most` before a compare.

Complexity: one process for each cell and run.
"""

import json
import os
import subprocess
import sys
import time

MIB = 1 << 20
FIELDS = ("Anonymous:", "Private_Hugetlb:", "Swap:")


def read_memory(path: str) -> int:
    """Return the bytes that the bench counts as held, or -1 for a process that ended."""
    try:
        with open(path, encoding="ascii") as handle:
            lines = handle.read().splitlines()
    except OSError:
        return -1
    found = {words[0]: int(words[1]) for words in (line.split() for line in lines) if words and words[0] in FIELDS}
    return sum(found.values()) * 1024 if found else -1


def read_status(pid: int, name: str) -> int:
    """Return a number of /proc/PID/status, or 0 for a process that ended."""
    try:
        with open(f"/proc/{pid}/status", encoding="ascii") as handle:
            for line in handle:
                if line.startswith(name):
                    return int(line.split()[1])
    except OSError:
        return 0
    return 0


def run_work(program: str, cell: str) -> str:
    """Run the work of one cell, and return the line of its numbers."""
    environment = {"JE_MALLOC_CONF": "background_thread:true"} if cell.endswith("jemalloc-bg") else {}
    started = time.monotonic()
    child = subprocess.Popen(
        ["setarch", "-R", program, "--work", cell], stdout=subprocess.PIPE, env=environment, text=True
    )
    readings: list[tuple[float, int]] = []
    threads = high = 0
    path = f"/proc/{child.pid}/smaps_rollup"
    while child.poll() is None:
        value = read_memory(path)
        if value >= 0:
            readings.append((time.monotonic() - started, value))
        threads = max(threads, read_status(child.pid, "Threads:"))
        high = max(high, read_status(child.pid, "VmHWM:"))
    text = child.stdout.read() if child.stdout else ""
    if child.returncode != 0:
        return f"{cell}: exit {child.returncode}"
    values = json.loads("{" + text + "}")
    most_at, most = max(readings, key=lambda item: item[1])
    small = [value for _, value in readings if value < 64 * MIB]
    shown = " ".join(f"{name}={value / MIB:.1f}" for name, value in values.items())
    return (
        f"{cell}: {shown} | outside: most={most / MIB:.1f} at {most_at:.2f}s of {readings[-1][0]:.2f}s, "
        f"readings={len(readings)}, small={[round(value / MIB, 1) for value in small[:12]]}, "
        f"threads={threads}, VmHWM={high / 1024:.1f}"
    )


def main() -> int:
    """Run each cell some times, and print its lines."""
    program, runs, cells = sys.argv[1], int(sys.argv[2]), sys.argv[3:]
    print(f"load {os.getloadavg()[0]:.0f}", flush=True)
    for cell in cells:
        for _ in range(runs):
            print(run_work(program, cell), flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())

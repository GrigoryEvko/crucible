"""bench_leftovers — the processes that a killed run of `loop bench` left on the reserved cores.

`loop bench` (assay.loop.bench) holds the lock of each core of its claim until
its program ended.  SIGKILL ends the command with no stop of the program: the
kernel frees the locks at once, and the program goes on in its scope below the
slice of the partition.  A new claim of these cores would measure beside it,
and no line of its report would tell.

So a claim reads the processes of the slice for each core that it locks, and
it takes no core on which one of them can run.  processes_on() gives them.  A
process whose affinity holds each CPU of the partition does not count: it is
the start of a run, between systemd-run and taskset, on the way to the cores
of its own claim.

`guard selftest tests.loop.test_bench_leftovers` does a test of the module.
"""

from __future__ import annotations

from collections.abc import Iterator
from pathlib import Path

PROC_ROOT = Path("/proc")
# The lines of the name and of the affinity of a process in /proc/PID/status.  The affinity is a hexadecimal mask in
# groups of 32 bits, such as "ffff0000,00000000".
NAME_LABEL = "Name:"
AFFINITY_LABEL = "Cpus_allowed:"


def slice_directory(cgroup_root: Path, slice_name: str) -> Path | None:
    """Return the directory of a slice at the first or the second level below the root of the cgroups, or None."""
    for directory in (cgroup_root / slice_name, *sorted(cgroup_root.glob(f"*/{slice_name}"))):
        if directory.is_dir():
            return directory
    return None


def slice_pids(directory: Path) -> Iterator[str]:
    """Give the pid of each process of a cgroup and of the cgroups below it.

    A cgroup can end during the walk, and its processes then ended too.  Complexity: linear in the cgroups and the
    processes of the slice.
    """
    for members in directory.rglob("cgroup.procs"):
        try:
            text = members.read_text(encoding="ascii")
        except OSError:
            continue
        yield from text.split()


def affinity_of(status: str) -> int:
    """Return the CPUs of a process as a bit mask, from the text of its status file, or 0 when no line gives them."""
    for line in status.splitlines():
        if line.startswith(AFFINITY_LABEL):
            return int(line.removeprefix(AFFINITY_LABEL).strip().replace(",", ""), 16)
    return 0


def name_of(status: str) -> str:
    """Return the name of a process from the text of its status file, or "?" when no line gives it."""
    for line in status.splitlines():
        if line.startswith(NAME_LABEL):
            return line.removeprefix(NAME_LABEL).strip()
    return "?"


def processes_on(core: int, directory: Path, cpus: tuple[int, ...], proc_root: Path = PROC_ROOT) -> tuple[str, ...]:
    """Return a text for each process of the slice that can run on a core, such as "pid 4242 (bench_memory)".

    The caller holds the lock of the core, so no run that is alive has a program there.

    Args:
        core: The core that the claim locked
        directory: The cgroup of the slice
        cpus: The CPUs of the partition of the slice
        proc_root: The directory of the processes

    Complexity: linear in the processes of the slice.
    """
    whole = sum(1 << cpu for cpu in cpus)
    found: list[str] = []
    for pid in slice_pids(directory):
        try:
            status = (proc_root / pid / "status").read_text(encoding="utf-8", errors="replace")
        except OSError:
            # The process ended after the read of its cgroup.
            continue
        affinity = affinity_of(status)
        if affinity >> core & 1 and affinity & whole != whole:
            found.append(f"pid {pid} ({name_of(status)})")
    return tuple(found)

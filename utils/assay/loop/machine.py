"""machine — the facts of one host that decide the times of its jobs: its CPUs, its memory, its kernel and its libraries.

A time of a test or of a compile tells nothing without the host that gave it.  So the database of the gate holds one
row for each host and each set of its facts (assay.loop.database), and each job names its host.  A new kernel or a
different count of CPUs gives a new row, and the earlier jobs keep the earlier one.

The facts come from /proc, /sys and the C library.  They name no address, no user and no path of a home directory,
because the repository holds them too.  A fact that the host does not give is 0 or an empty text.

The settings of the kernel also decide the time of a core, and a person can change them at any time (kernel_settings()).
A time from before such a change is no measure for a time after it (assay.loop.core_times).

`python3 utils/bin/guard selftest tests.loop.test_machine` does the test of the module.
"""

import hashlib
import os
from collections.abc import Sequence
from dataclasses import dataclass
from pathlib import Path

# The root of the files of the facts.  A test gives a planted one.
ROOT = Path("/")
CPU_FOLDER = "sys/devices/system/cpu"
NODE_FOLDER = "sys/devices/system/node"
HUGE_PAGES_FILE = "sys/kernel/mm/transparent_hugepage/enabled"
KB_PER_MB = 1024
# The settings of the kernel that change the time of a core or of its memory, by their names.
SETTING_FILES = {
    "numa_balancing": "proc/sys/kernel/numa_balancing",
    "timer_migration": "proc/sys/kernel/timer_migration",
    "watermark_scale_factor": "proc/sys/vm/watermark_scale_factor",
    "min_free_kbytes": "proc/sys/vm/min_free_kbytes",
    "governor": f"{CPU_FOLDER}/cpu0/cpufreq/scaling_governor",
}
BOOT_FILE = "proc/cmdline"
DIGEST_LETTERS = 12


@dataclass(frozen=True, slots=True)
class Machine:
    """The facts of one host.  `threads` counts the CPUs that the system runs, and `usable` those of this process."""

    host: str
    cpu_model: str
    sockets: int
    cores: int
    threads: int
    usable: int
    l3_groups: int
    l3_mb: int
    numa_nodes: int
    memory_mb: int
    hypervisor: str
    kernel: str
    libc: str
    huge_pages: str


def read_text(path: Path) -> str:
    """Return the text of a file of the system with no space at its ends, or an empty text for a file that does not read."""
    try:
        return path.read_text(encoding="utf-8", errors="replace").strip()
    except OSError:
        return ""


def numbers_in(text: str) -> list[int]:
    """Return the numbers of a list such as 0-3,8, as the kernel writes the CPUs and the nodes.

    A list can have a gap, because a host can run without some of its CPUs.
    """
    found: list[int] = []
    for part in filter(None, text.split(",")):
        first, _, last = part.partition("-")
        if first.isdigit() and (last or first).isdigit():
            found.extend(range(int(first), int(last or first) + 1))
    return found


def size_mb(text: str) -> int:
    """Return the megabytes of a size of the kernel, such as 16384K or 32M, and 0 for a different text."""
    number, unit = text[:-1], text[-1:]
    if not number.isdigit():
        return 0
    return int(number) // KB_PER_MB if unit == "K" else int(number) if unit == "M" else 0


def value_of(text: str, name: str) -> str:
    """Return the value of the first line NAME : VALUE of a file such as /proc/cpuinfo, or an empty text."""
    for line in text.splitlines():
        found, _, value = line.partition(":")
        if found.strip() == name:
            return value.strip()
    return ""


def l3_caches(root: Path, online: Sequence[int]) -> dict[str, int]:
    """Return the size in MB of each L3 cache of the CPUs `online`, by the list of the CPUs that share it.

    Complexity: one read for each cache of each CPU.
    """
    found: dict[str, int] = {}
    for cpu in online:
        for cache in sorted((root / CPU_FOLDER / f"cpu{cpu}" / "cache").glob("index*")):
            if read_text(cache / "level") == "3":
                found[read_text(cache / "shared_cpu_list")] = size_mb(read_text(cache / "size"))
    return found


def read_machine(root: Path = ROOT) -> Machine:
    """Return the facts of this host.  Complexity: linear in its CPUs."""
    cpus = read_text(root / "proc/cpuinfo")
    system = os.uname()
    online = numbers_in(read_text(root / CPU_FOLDER / "online"))
    places = set()
    for cpu in online:
        topology = root / CPU_FOLDER / f"cpu{cpu}" / "topology"
        places.add((read_text(topology / "physical_package_id"), read_text(topology / "core_id")))
    caches = l3_caches(root, online)
    memory = value_of(read_text(root / "proc/meminfo"), "MemTotal").split()
    is_guest = "hypervisor" in value_of(cpus, "flags").split()
    huge = read_text(root / HUGE_PAGES_FILE)
    return Machine(
        host=system.nodename,
        cpu_model=value_of(cpus, "model name"),
        sockets=len({package for package, _ in places}),
        cores=len(places),
        threads=len(online),
        usable=len(os.sched_getaffinity(0)),
        l3_groups=len(caches),
        l3_mb=sum(caches.values()),
        numa_nodes=len(numbers_in(read_text(root / NODE_FOLDER / "online"))),
        memory_mb=int(memory[0]) // KB_PER_MB if memory and memory[0].isdigit() else 0,
        hypervisor=(read_text(root / "sys/hypervisor/type") or "yes") if is_guest else "",
        kernel=system.release,
        libc=os.confstr("CS_GNU_LIBC_VERSION") or "",
        huge_pages=huge.partition("[")[2].partition("]")[0],
    )


def kernel_settings(root: Path = ROOT) -> str:
    """Return the processor, the kernel and its settings as one text, such as "cpu=MODEL, kernel=7.2.15, governor=none".

    Two equal texts tell that two times of a core come from one state of the host.  The command line of the boot stands
    in the text as a digest, because it can hold an address and a name of a disk.  A setting that the host does not give
    is "none".
    """
    huge = read_text(root / HUGE_PAGES_FILE).partition("[")[2].partition("]")[0]
    values = {
        "cpu": value_of(read_text(root / "proc/cpuinfo"), "model name"),
        "kernel": os.uname().release,
        "huge_pages": huge,
        **{name: read_text(root / path) for name, path in SETTING_FILES.items()},
        "boot": hashlib.sha256(read_text(root / BOOT_FILE).encode()).hexdigest()[:DIGEST_LETTERS],
    }
    return ", ".join(f"{name}={value or 'none'}" for name, value in values.items())

"""The test of the facts of a host (assay.loop.machine), on a planted /proc and /sys and on this host.

`guard selftest tests.loop.test_machine` runs the test.  Each case writes one line.  Exit 0 when each case holds, else 1.
"""

import tempfile
from pathlib import Path

from assay.core import testing
from assay.loop import machine

# The CPUs of the planted host: the number, the socket, the core, the CPUs that share its L3 cache, and the size of it.
# CPU 3 does not run, so the list of the kernel has a gap there.
PLANTED = ((0, 0, 0, "0-1", "32768K"), (1, 0, 0, "0-1", "32768K"), (2, 1, 0, "2", "16M"), (4, 1, 1, "4", "16M"))
FILES = {
    "proc/cpuinfo": "processor\t: 0\nmodel name\t: Planted CPU\nflags\t\t: fpu hypervisor sse2\n\nprocessor\t: 1\n",
    "proc/meminfo": "MemTotal:        2097152 kB\nMemFree:          1024 kB\n",
    "sys/devices/system/cpu/online": "0-2,4\n",
    "sys/devices/system/node/online": "0-1\n",
    "sys/kernel/mm/transparent_hugepage/enabled": "always [madvise] never\n",
}


def plant(root: Path) -> None:
    """Write the files of the planted host."""
    files = dict(FILES)
    for cpu, socket, core, shared, size in PLANTED:
        folder = f"{machine.CPU_FOLDER}/cpu{cpu}"
        files[f"{folder}/topology/physical_package_id"] = f"{socket}\n"
        files[f"{folder}/topology/core_id"] = f"{core}\n"
        files[f"{folder}/cache/index2/level"] = "2\n"
        files[f"{folder}/cache/index3/level"] = "3\n"
        files[f"{folder}/cache/index3/shared_cpu_list"] = f"{shared}\n"
        files[f"{folder}/cache/index3/size"] = f"{size}\n"
    for name, text in files.items():
        path = root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")
    (root / machine.CPU_FOLDER / "cpu3").mkdir()


def text_cases(expect: testing.Expect) -> None:
    """Hold the reads of a list, of a size and of a value."""
    expect("a list with a gap gives its numbers", machine.numbers_in("0-2,4,6-7") == [0, 1, 2, 4, 6, 7])
    expect("an empty and a damaged list give no number", machine.numbers_in("") == machine.numbers_in("a-b,") == [])
    sizes = [machine.size_mb(text) for text in ("16384K", "32M", "", "K", "12")]
    expect(f"a size of the kernel gives megabytes: {sizes}", sizes == [16, 32, 0, 0, 0])
    expect("a value of a file has no space at its ends", machine.value_of("name\t:  a b \n", "name") == "a b")
    expect("an absent name gives an empty text", machine.value_of("names : a\n", "name") == "")


def planted_cases(expect: testing.Expect) -> None:
    """Hold the facts of a planted host with a CPU that does not run, and of a host that gives no file."""
    with tempfile.TemporaryDirectory(prefix="test-machine-") as scratch:
        root = Path(scratch)
        bare = machine.read_machine(root)
        expect(
            "a host with no file gives zeros and empty texts",
            (bare.cpu_model, bare.sockets, bare.threads, bare.l3_mb, bare.memory_mb, bare.hypervisor, bare.huge_pages)
            == ("", 0, 0, 0, 0, "", ""),
        )
        plant(root)
        found = machine.read_machine(root)
        counts = (found.sockets, found.cores, found.threads, found.l3_groups, found.l3_mb, found.numa_nodes)
        expect(f"a CPU that does not run counts nowhere: {counts}", counts == (2, 3, 4, 3, 64, 2))
        rest = (found.cpu_model, found.memory_mb, found.hypervisor, found.huge_pages)
        expect(f"the other facts come from their files: {rest}", rest == ("Planted CPU", 2048, "yes", "madvise"))


def setting_cases(expect: testing.Expect) -> None:
    """Hold the text of the settings of the kernel, which changes with each of them and names no address."""
    with tempfile.TemporaryDirectory(prefix="test-machine-") as scratch:
        root = Path(scratch)
        expect("a host with no file has settings too", "governor=none" in machine.kernel_settings(root))
        plant(root)
        boot, scan = root / machine.BOOT_FILE, root / machine.SETTING_FILES["numa_balancing"]
        scan.parent.mkdir(parents=True)
        boot.write_text("root=/dev/vda ip=192.0.2.7 nohz_full=2,4\n", encoding="utf-8")
        scan.write_text("0\n", encoding="utf-8")
        first = machine.kernel_settings(root)
        expect(
            f"the settings are one text with a name for each value: {first}",
            first.startswith("cpu=Planted CPU, kernel=") and ", huge_pages=madvise, numa_balancing=0, " in first,
        )
        expect("they hold no address of the boot", "192.0.2.7" not in first and "vda" not in first)
        expect("two reads give one text", machine.kernel_settings(root) == first)
        scan.write_text("1\n", encoding="utf-8")
        second = machine.kernel_settings(root)
        boot.write_text("root=/dev/vda ip=192.0.2.7 nohz_full=2,4,6\n", encoding="utf-8")
        expect(
            "a setting and a word of the boot each change the text",
            len({first, second, machine.kernel_settings(root)}) == 3,
        )


def own_cases(expect: testing.Expect) -> None:
    """Hold the facts of this host against each other, and that two reads give one record."""
    found = machine.read_machine()
    expect(f"this host has a place for each CPU: {found}", 0 < found.sockets <= found.cores <= found.threads)
    expect("this process uses at most the CPUs that run", 0 < found.usable <= found.threads)
    expect("two reads give one record", machine.read_machine() == found)


def main(argv: list[str]) -> int:
    """Run each group of cases, and return 0 when each case holds."""
    return testing.run(__name__.removeprefix("assay."), argv, (text_cases, planted_cases, setting_cases, own_cases))

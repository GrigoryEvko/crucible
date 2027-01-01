"""The test of the end of a run of `loop bench` (assay.loop.bench_leftovers, and the end of a run of assay.loop.bench).

`guard selftest tests.loop.test_bench_leftovers` runs the test.  Each case
writes one line.  Exit 0 when each case holds, else 1.

The cases of a killed run plant a partition with two cores and the status
files of some processes.  A claim must take no core on which a process of the
slice can run, and it must name the process.  The case of a stop starts a
command whose program ignores the signal and ends by itself.  The command must
end after the program.
"""

import contextlib
import io
import os
import signal
import subprocess
import sys
import tempfile
from pathlib import Path

from assay.core import testing
from assay.core.paths import REPO_ROOT
from assay.loop import bench, bench_leftovers
from assay.loop.bench_groups import Share

CPUS = (224, 226)
SLICE = "bench.slice"
# The command of the case of a stop: it runs a program through the runner of a bench, on no reserved core.  The
# program ignores the stop signals, tells that it started, and then ends by itself.
STOPPED_COMMAND = """
import sys
from pathlib import Path
from assay.loop import bench
folder = Path(sys.argv[1])
program = (
    "sh", "-c", f"trap '' INT TERM HUP; : > '{folder}/started'; sleep 1; : > '{folder}/ended'"
)
where = bench.Placement((), bench.Reserved(), ())
sys.exit(
    bench.stopped_in_order(
        lambda: bench.run_placed(program, where, "planted", Path("/bin/sh"), folder, folder / "records").exit or 0
    )
)
"""


def plant(path: Path, text: str) -> None:
    """Write a file and the directories above it."""
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="ascii")


def plant_host(work: Path) -> bench.Roots:
    """Plant a host with one partition of two cores and no process in it, and return its roots."""
    roots = bench.Roots(work / "locks", work / "cpu", work / "cgroup", work / "proc", work / "stat")
    for cpu in CPUS:
        plant(roots.cpu_root / f"cpu{cpu}" / "topology" / "thread_siblings_list", f"{cpu}\n")
    plant(roots.cgroup_root / SLICE / "cpuset.cpus.partition", "isolated\n")
    plant(roots.cgroup_root / SLICE / "cpuset.cpus.effective", "224,226\n")
    plant(roots.cgroup_root / SLICE / "cgroup.procs", "")
    return roots


def mask_of(cpus: tuple[int, ...]) -> str:
    """Return CPUs as the mask of a status file: groups of 32 bits, the highest first."""
    value = sum(1 << cpu for cpu in cpus)
    groups = [f"{value >> shift & 0xFFFFFFFF:08x}" for shift in range(224, -1, -32)]
    return ",".join(groups)


def plant_process(roots: bench.Roots, pid: int, name: str, cpus: tuple[int, ...]) -> None:
    """Plant a process in a scope of the slice, with its name and its affinity."""
    plant(roots.cgroup_root / SLICE / f"run-{pid}.scope" / "cgroup.procs", f"{pid}\n")
    plant(roots.proc_root / str(pid) / "status", f"Name:\t{name}\nCpus_allowed:\t{mask_of(cpus)}\n")


def claimed_cores(roots: bench.Roots, count: int, share: Share = Share.SHARED) -> tuple[tuple[int, ...] | None, str]:
    """Take a claim on the planted host, and return its cores, or None when it waits, and the warnings."""
    hooks = bench.Hooks(lambda core: 0, bench.stop_waiting, lambda: 0.0, lambda core: None)
    said = io.StringIO()
    with contextlib.redirect_stderr(said), contextlib.redirect_stdout(io.StringIO()):
        try:
            with bench.claimed(bench.Settings("b", "p"), bench.CoreCount(count), roots, hooks, share=share) as where:
                return where.cores, said.getvalue()
        except bench.Waited:
            return None, said.getvalue()


def killed_run_cases(expect: testing.Expect) -> None:
    """Check that a claim takes no core with a process of a killed run."""
    with tempfile.TemporaryDirectory(prefix="test-bench-leftovers-") as directory:
        roots = plant_host(Path(directory))
        expect("a claim of two cores takes both cores of a slice with no process", claimed_cores(roots, 2)[0] == CPUS)
        plant_process(roots, 4242, "bench_memory", (224,))
        cores, said = claimed_cores(roots, 1)
        expect(
            "a claim takes the free core beside a process of a killed run, and it names the process and its core",
            cores == (226,) and "pid 4242 (bench_memory) runs on cpu224 with no lock" in said,
        )
        cores, said = claimed_cores(roots, 1, Share.ALONE)
        expect(
            "a claim that is alone waits while such a process runs on a core of its L3 group, and it names the process",
            cores is None and "pid 4242 (bench_memory) runs on cpu224 with no lock" in said,
        )
        cores, said = claimed_cores(roots, 2)
        expect(
            "a claim that needs the core of the process waits, and it names the process one time",
            cores is None and said.count("pid 4242") == 1,
        )
        plant(roots.proc_root / "4242" / "status", f"Name:\tsystemd-run\nCpus_allowed:\t{mask_of(CPUS)}\n")
        expect(
            "a process with each CPU of the partition is the start of a run, and it keeps no core",
            claimed_cores(roots, 2)[0] == CPUS,
        )
        (roots.proc_root / "4242" / "status").unlink()
        expect(
            "a process that ended after the read of its cgroup keeps no core",
            claimed_cores(roots, 2)[0] == CPUS,
        )
    expect(
        "the mask of a status file gives the CPUs above 32 too",
        bench_leftovers.affinity_of(f"Cpus_allowed:\t{mask_of((3, 224))}\n") == 1 << 3 | 1 << 224,
    )


def stop_cases(expect: testing.Expect) -> None:
    """Check that a stopped command ends after its program, for each stop signal."""
    for number in (signal.SIGTERM, signal.SIGHUP, signal.SIGINT):
        with tempfile.TemporaryDirectory(prefix="test-bench-stop-") as directory:
            folder = Path(directory)
            environment = {**os.environ, "PYTHONPATH": str(REPO_ROOT / "utils")}
            with subprocess.Popen(
                [sys.executable, "-c", STOPPED_COMMAND, directory],
                env=environment,
                stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL,
                start_new_session=True,
            ) as running:
                while not (folder / "started").exists() and running.poll() is None:
                    os.sched_yield()
                running.send_signal(number)
                status = running.wait()
            expect(
                f"{number.name} ends the command with 130, after its program ended",
                status == 130 and (folder / "ended").exists(),
            )


def main(argv: list[str]) -> int:
    """Run each case, and write one line for each."""
    return testing.run(__name__.removeprefix("assay."), argv, (killed_run_cases, stop_cases))

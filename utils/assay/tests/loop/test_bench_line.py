"""The test of the line of the claims that wait for reserved cores (assay.loop.bench_line).

`guard selftest tests.loop.test_bench_line` runs the test.  Each case writes
one line.  Exit 0 when each case holds, else 1.

The cases plant a partition of four cores and drive the clock of each claim, so
no case waits.
"""

import contextlib
import io
import subprocess
import sys
import tempfile
from collections.abc import Callable, Iterator
from pathlib import Path

from assay.core import testing
from assay.core.paths import REPO_ROOT
from assay.loop import bench, bench_line

CPUS = (224, 226, 228, 230)
SLICE = "bench.slice"
# A process that takes a place in the line of its argument and ends without giving it back.
ENDED_CLAIM = """
import os, sys
from pathlib import Path
from assay.loop import bench_line
bench_line.Line(Path(sys.argv[1])).join(0.0, "4 cores for an ended process")
os._exit(0)
"""


def plant(path: Path, text: str) -> None:
    """Write a file and the directories above it."""
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="ascii")


class Host:
    """A planted host with one partition of four cores, and the clock of its claims."""

    def __init__(self, work: Path) -> None:
        """Plant the partition with no process in it, at the time 0."""
        self.now = 0.0
        self.roots = bench.Roots(work / "locks", work / "cpu", work / "cgroup", work / "proc")
        self.locks = work / "locks"
        for cpu in CPUS:
            plant(self.roots.cpu_root / f"cpu{cpu}" / "topology" / "thread_siblings_list", f"{cpu}\n")
        plant(self.roots.cgroup_root / SLICE / "cpuset.cpus.partition", "isolated\n")
        plant(self.roots.cgroup_root / SLICE / "cpuset.cpus.effective", "224,226,228,230\n")
        plant(self.roots.cgroup_root / SLICE / "cgroup.procs", "")

    def plant_leftover(self, pid: int, cpu: int) -> None:
        """Plant a process of a killed run that can run on one core."""
        groups = [f"{(1 << cpu) >> shift & 0xFFFFFFFF:08x}" for shift in range(224, -1, -32)]
        plant(self.roots.cgroup_root / SLICE / f"run-{pid}.scope" / "cgroup.procs", f"{pid}\n")
        plant(self.roots.proc_root / str(pid) / "status", f"Name:\tleft\nCpus_allowed:\t{','.join(groups)}\n")

    def claim(
        self,
        count: int,
        pause: Callable[[float], None] = bench.stop_waiting,
        turn: bench_line.Turn = bench_line.Turn.IN_LINE,
    ) -> contextlib.AbstractContextManager[bench.Placement]:
        """Return a claim whose wait between two tries is `pause`."""
        hooks = bench.Hooks(lambda core: 0, pause, lambda: self.now, lambda core: None)
        return bench.claimed(bench.Settings("b", "p"), bench.CoreCount(count), self.roots, hooks, turn)

    def taken(self, count: int, turn: bench_line.Turn = bench_line.Turn.IN_LINE) -> tuple[int, str]:
        """Take a claim and end it, and return the count of its cores, or 0 when it waits, and what it printed."""
        said = io.StringIO()
        with contextlib.redirect_stdout(said), contextlib.redirect_stderr(said):
            try:
                with self.claim(count, turn=turn) as where:
                    return len(where.cores), said.getvalue()
            except bench.Waited:
                return 0, said.getvalue()

    def places(self) -> int:
        """Return the count of the files of the line."""
        return len(tuple((self.locks / bench_line.LINE_DIR).glob("*")))


@contextlib.contextmanager
def planted_host() -> Iterator[Host]:
    """Give a planted host in a directory of its own."""
    with tempfile.TemporaryDirectory(prefix="test-bench-line-") as directory:
        yield Host(Path(directory))


def order_cases(expect: testing.Expect) -> None:
    """Check who goes first while one claim waits."""
    with planted_host() as host, contextlib.closing(bench_line.Line(host.locks)) as oldest:
        oldest.join(0.0, "4 cores for pid 4242")
        host.now = bench_line.PATIENCE_S - 1
        expect("a small claim goes before a claim that waits for less than PATIENCE_S", host.taken(1)[0] == 1)
        host.now = bench_line.PATIENCE_S
        count, said = host.taken(1)
        expect(
            f"after PATIENCE_S a small claim waits with free cores, and it names the older claim: {said.strip()}",
            count == 0 and "an older claim goes first (4 cores for pid 4242)" in said,
        )
        expect(
            "a claim of the compare with main goes at once",
            host.taken(1, bench_line.Turn.AT_ONCE)[0] == 1,
        )
        oldest.close()
        expect("the small claim gets a core when the older claim left the line", host.taken(1)[0] == 1)
        expect("each claim that ended gave its place back", host.places() == 0)


def large_claim_cases(expect: testing.Expect) -> None:
    """Check that a claim of each core gets them between small claims that follow one another."""
    with planted_host() as host, contextlib.redirect_stdout(io.StringIO()), contextlib.ExitStack() as small:
        small.enter_context(host.claim(1))
        refused: list[float] = []

        def follow(seconds: float) -> None:
            """End the small claim that runs, and start the next one, as a queue of short benches does."""
            host.now += seconds
            small.close()
            try:
                small.enter_context(host.claim(1))
            except bench.Waited:
                refused.append(host.now)

        with host.claim(4, follow) as whole:
            cores, places = whole.cores, host.places()
    expect(
        f"a claim of each core gets them at the first try after PATIENCE_S: at {host.now:g} s",
        cores == CPUS and refused == [host.now] and host.now == bench_line.PATIENCE_S,
    )
    expect("a claim that holds its cores has no place in the line", places == 0)


def bound_cases(expect: testing.Expect) -> None:
    """Check that a claim that cannot get its cores does not keep the others from them for ever."""
    with planted_host() as host, contextlib.redirect_stdout(io.StringIO()), host.claim(1):
        tries: list[tuple[float, int]] = []

        def look(seconds: float) -> None:
            """Try a small claim beside the wait, and stop the wait after the bound."""
            host.now += seconds
            tries.append((host.now, host.taken(1)[0]))
            if host.now > bench_line.PATIENCE_S + bench_line.FIRST_S + 2 * bench.WAIT_S:
                raise bench.Waited(seconds)

        with contextlib.suppress(bench.Waited), host.claim(4, look):
            tries.clear()
        places = host.places()
    kept = [now for now, count in tries if count == 0]
    expect(
        f"a claim keeps the others from the cores for FIRST_S and one try at most: {kept[:1]} s to {kept[-1:]} s",
        bool(kept)
        and kept[0] == bench_line.PATIENCE_S
        and bench_line.FIRST_S - bench.WAIT_S <= kept[-1] - kept[0] <= bench_line.FIRST_S + bench.WAIT_S,
    )
    expect("the others run after that time", bool(tries) and tries[-1][1] == 1)
    expect("a claim that stopped its wait gave its place back", places == 0)
    with planted_host() as host, contextlib.redirect_stdout(io.StringIO()):
        host.plant_leftover(4242, 224)
        counts: list[int] = []

        def look_beside(seconds: float) -> None:
            """Try a small claim beside the wait for a process of a killed run."""
            host.now += seconds
            counts.append(host.taken(1)[0])
            if host.now > 2 * bench_line.PATIENCE_S:
                raise bench.Waited(seconds)

        with (
            contextlib.redirect_stderr(io.StringIO()),
            contextlib.suppress(bench.Waited),
            host.claim(4, look_beside),
        ):
            counts.clear()
    expect(
        "a claim that waits for a process of a killed run keeps no other claim from the cores",
        bool(counts) and 0 not in counts,
    )


def ended_cases(expect: testing.Expect) -> None:
    """Check that the place of a process that ended keeps no claim from the cores."""
    with planted_host() as host:
        host.locks.mkdir()
        subprocess.run(
            [sys.executable, "-c", ENDED_CLAIM, str(host.locks)],
            env={"PYTHONPATH": str(REPO_ROOT / "utils")},
            check=True,
        )
        was_there = host.places() == 1
        host.now = bench_line.PATIENCE_S * 2
        expect(
            "a claim goes before the place of a process that ended, and it removes that place",
            was_there and host.taken(4)[0] == 4 and host.places() == 0,
        )


def main(argv: list[str]) -> int:
    """Run each case, and write one line for each."""
    return testing.run(
        __name__.removeprefix("assay."), argv, (order_cases, large_claim_cases, bound_cases, ended_cases)
    )

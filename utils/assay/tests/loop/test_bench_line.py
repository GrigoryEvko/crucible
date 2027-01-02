"""The test of the line of the claims that wait for reserved cores (assay.loop.bench_line).

`guard selftest tests.loop.test_bench_line` runs the test.  Each case writes
one line.  Exit 0 when each case holds, else 1.

The cases plant a partition of four cores and drive the clock of each claim, so
no case waits.
"""

import contextlib
import dataclasses
import io
import os
import subprocess
import sys
import tempfile
from collections.abc import Callable, Iterator
from pathlib import Path

from assay.core import testing
from assay.core.paths import REPO_ROOT
from assay.loop import bench, bench_line
from assay.loop.bench_groups import Share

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
# A process whose tools stand in the repository of its first argument.  It claims each core of the host that its second
# argument holds, with the lock files of the host (hold_each_core()).
CLAIM_OF_A_REPOSITORY = """
import sys
from pathlib import Path
from assay.core import paths
paths.REPO_ROOT = Path(sys.argv[1])
from assay.tests.loop import test_bench_line
test_bench_line.hold_each_core(Path(sys.argv[2]))
"""
# The answers of such a process: it holds its cores, or a different claim keeps them from it.
HELD = "held"
WAITS = "waits"


def plant(path: Path, text: str) -> None:
    """Write a file and the directories above it."""
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="ascii")


class Host:
    """A planted host with one partition of four cores, and the clock of its claims."""

    def __init__(self, work: Path) -> None:
        """Plant the partition with no process in it, at the time 0."""
        self.now = 0.0
        self.roots = bench.Roots(work / "locks", work / "cpu", work / "cgroup", work / "proc", work / "stat")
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
        at_most_s: float | None = None,
    ) -> contextlib.AbstractContextManager[bench.Placement]:
        """Return a claim whose wait between two tries is `pause`.

        It shares the one L3 group of the host, so small claims can run beside each other.
        """
        hooks = bench.Hooks(lambda core: 0, pause, lambda: self.now, lambda core: None)
        cores = bench.CoreCount(count)
        return bench.claimed(bench.Settings("b", "p"), cores, self.roots, hooks, turn, Share.SHARED, at_most_s)

    def taken(
        self, count: int, turn: bench_line.Turn = bench_line.Turn.IN_LINE, at_most_s: float | None = None
    ) -> tuple[int, str]:
        """Take a claim and end it, and return the count of its cores, or 0 when it waits, and what it printed."""
        said = io.StringIO()
        with contextlib.redirect_stdout(said), contextlib.redirect_stderr(said):
            try:
                with self.claim(count, turn=turn, at_most_s=at_most_s) as where:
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


def compare_cases(expect: testing.Expect) -> None:
    """Check that no other claim takes a core while the compare with main waits for its cores."""
    with planted_host() as host, contextlib.redirect_stdout(io.StringIO()), contextlib.ExitStack() as held:
        host.now = 1.0e9
        held.enter_context(host.claim(1))
        beside: list[int] = []

        def look(seconds: float) -> None:
            """Try a small claim beside the wait of the compare, and then end the claim that holds a core."""
            host.now += seconds
            beside.append(host.taken(1)[0])
            held.close()

        with host.claim(4, look, bench_line.Turn.AT_ONCE) as whole:
            cores = whole.cores
    expect(
        f"no claim starts while the compare with main waits, so it gets the cores at its second try: {beside}",
        beside == [0] and cores == CPUS,
    )
    with planted_host() as host, contextlib.redirect_stdout(io.StringIO()):
        host.plant_leftover(4242, 224)
        counts: list[int] = []

        def look_beside(seconds: float) -> None:
            """Try a small claim beside a compare that waits for a process of a killed run."""
            counts.append(host.taken(1)[0])
            raise bench.Waited(seconds)

        with (
            contextlib.redirect_stderr(io.StringIO()),
            contextlib.suppress(bench.Waited),
            host.claim(4, look_beside, bench_line.Turn.AT_ONCE),
        ):
            counts.clear()
    expect("a compare that waits for a process of a killed run keeps no other claim from the cores", counts == [1])


def booking_cases(expect: testing.Expect) -> None:
    """Check which claims start while a landing books the cores."""
    short_s = bench_line.SHORT_S
    with planted_host() as host, contextlib.closing(bench_line.Line(host.locks)) as older:
        with bench_line.booked(host.locks, "the landing of 1a2b3c4d5e"):
            count, said = host.taken(1)
            reason = "the landing of 1a2b3c4d5e needs the reserved cores soon"
            expect(
                f"beside a booking, a claim with no limit waits, and it names the landing and the option: {said}",
                count == 0 and reason in said and "--at-most 180" in said,
            )
            expect("a claim that waits for a landing has no place in the line", host.places() == 1)
            expect("a claim of more than SHORT_S waits too", host.taken(1, at_most_s=short_s + 1)[0] == 0)
            expect("a claim of SHORT_S starts beside a booking", host.taken(1, at_most_s=short_s)[0] == 1)
            expect("the compare with main starts beside a booking", host.taken(4, bench_line.Turn.AT_ONCE)[0] == 4)
            older.join(0.0, "4 cores for pid 4242")
            host.now = bench_line.PATIENCE_S
            expect("a short claim keeps the order of the line", host.taken(1, at_most_s=short_s)[0] == 0)
            older.close()
            bench_line.end_bookings(host.locks)
            expect("a claim with no limit starts when the compare ended the booking", host.taken(4)[0] == 4)
        with bench_line.booked(host.locks, "the landing of 1a2b3c4d5e"):
            held = host.taken(1)[0]
        expect("the end of the landing ends the booking", held == 0 and host.taken(1)[0] == 1 and host.places() == 0)


def limit_cases(expect: testing.Expect) -> None:
    """Check that a claim with a limit ends its programs at that time."""
    with planted_host() as host, contextlib.redirect_stdout(io.StringIO()):
        with host.claim(1) as where:
            host.now = 1.0e6
            has_no_end = where.claim is not None and where.claim.left_s() > 1e9
            expect("a claim with no limit holds its cores for ever", has_no_end)
        with host.claim(1, at_most_s=100.0) as where:
            assert where.claim is not None
            host.now += 30.0
            left = where.claim.left_s()
            host.now += 70.0
            try:
                where.claim.left_s()
                refusal = ""
            except bench.BenchError as problem:
                refusal = str(problem)
    expect(f"the limit counts from the time at which the claim got its cores: {left:g} s are left", left == 70.0)
    expect(f"no program starts after the limit: {refusal}", "--at-most" in refusal)


def word_cases(expect: testing.Expect) -> None:
    """Check that each form of the command reads --at-most, and that it refuses a time that is no count of seconds."""
    targets = bench.parse(["--at-most", "90", "bench_a"])
    command = bench.parse(["--cores", "2", "--at-most", "90", "--command", "--", "true"])
    expect("the targets and the command read --at-most", targets.at_most_s == command.at_most_s == 90.0)
    expect("a claim has no limit with no --at-most", bench.parse(["bench_a"]).at_most_s is None)
    refused = []
    for seconds in ("0", "-5", "3m", ""):
        try:
            bench.parse(["--at-most", seconds, "bench_a"])
        except bench.BenchError:
            refused.append(seconds)
    expect(f"--at-most refuses a time that is no count of seconds: {refused}", len(refused) == 4)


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
        plant(host.locks / bench_line.LINE_DIR / f"{bench_line.BOOKING_PREFIX}1-1", "the landing of an ended process")
        expect(
            "the booking of a process that ended binds no claim, and the next claim removes it",
            host.taken(4)[0] == 4 and host.places() == 0,
        )


def hold_each_core(work: Path) -> None:
    """Claim each core of the host that `work` holds, print HELD or WAITS, and hold the cores until the input ends."""
    host = Host(work)
    host.roots = dataclasses.replace(host.roots, lock_dir=None)
    try:
        with contextlib.redirect_stdout(io.StringIO()), host.claim(len(CPUS)):
            print(HELD, file=sys.__stdout__, flush=True)
            sys.stdin.read()
    except bench.Waited:
        print(WAITS, flush=True)


@contextlib.contextmanager
def claim_of(repository: Path, work: Path) -> Iterator[str]:
    """Start a process of a repository that claims each core, and give its answer.  The claim lasts for the block."""
    environment = {
        "HOME": str(work),
        "PATH": os.environ.get("PATH", os.defpath),
        "PYTHONPATH": str(REPO_ROOT / "utils"),
        "XDG_CACHE_HOME": str(work / "caches"),
    }
    words = [sys.executable, "-c", CLAIM_OF_A_REPOSITORY, str(repository), str(work)]
    with subprocess.Popen(words, stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, env=environment) as process:
        assert process.stdin is not None and process.stdout is not None
        yield process.stdout.readline().strip()
        process.stdin.close()


def repository_cases(expect: testing.Expect) -> None:
    """Check that two trees of one user on one host do not hold one core at the same time, whatever their repositories are.

    The tree of a landing is a repository of its own, and it runs its benches on the cores that each work tree claims.
    """
    with tempfile.TemporaryDirectory(prefix="test-bench-line-") as directory:
        work = Path(directory)
        first, second, copy = work / "first", work / "second", work / "copy"
        for repository in (first, second):
            subprocess.run(["git", "init", "--quiet", str(repository)], check=True)
        copy.mkdir()
        for name, tree in (("a second repository", second), ("a copy with no repository", copy)):
            with claim_of(first, work) as held, claim_of(tree, work) as beside:
                answers = (held, beside)
            expect(f"a claim of {name} waits for the cores of the first one: {answers}", answers == (HELD, WAITS))
            with claim_of(tree, work) as after:
                expect(f"{name} gets the cores after the claim of the first one: {after}", after == HELD)


def main(argv: list[str]) -> int:
    """Run each case, and write one line for each."""
    return testing.run(
        __name__.removeprefix("assay."),
        argv,
        (
            order_cases,
            large_claim_cases,
            bound_cases,
            compare_cases,
            booking_cases,
            limit_cases,
            word_cases,
            ended_cases,
            repository_cases,
        ),
    )

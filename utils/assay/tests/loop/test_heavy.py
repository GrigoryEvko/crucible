"""The test of the lock of the heavy steps and of the job count that the memory gives a step (assay.loop.heavy).

`guard selftest tests.loop.test_heavy` runs the test.  Each case writes one
line.  Exit 0 when each case holds, else 1.

The cases read a planted file of the memory.  They give the job count a
planted reader, and a step must read it one time and must not wait.  They
make sure that a linked work tree of a planted repository finds the lock of
the main work tree.  They also make sure that the lock is exclusive while a
step holds it.  A session of the gate must let a step of the gate go first.
A different step must wait for the session, also when it gets the lock after
the session starts.  The check of a thread that waits for a lock must see
the thread in each read while other processes take and free many locks.  Each
lock file must stand in the directory of its host, and an NFS client must
accept each lock.

The cases of the pool use a planted pool.  A lease must keep its cap, take
only free slots, grow while its job uses each slot, and give idle slots
back.  SIGKILL of a holder must free each of its slots.  A lease that holds
each slot must give its idle slots above its fair share to a hungry lease.
A lease that is not of the gate must give its idle slots to a waiting lease
of the gate, and a waiting exclusive step must stop each new lease.  A lease
must start and grow only into the room below the runnable limit of its pool.
While the free memory of the host is short, a lease that is not of the gate
must give back each slot above one when its jobs end, and it must grow again
after that time.

A signal to `loop heavy` must interrupt its command, and no process of the
command goes on after it.  Two builds of one build directory must not run at
the same time, also when SIGKILL ended the `loop heavy` of the first one and
its command goes on.

The cases of the quiet window run on a planted clock.  A window must hold
nothing while it waits for a session of the gate, it must keep new leases out
only for its drain, and each of its two bounds must refuse it.
"""

import contextlib
import errno
import fcntl
import functools
import math
import os
import platform
import signal
import sys
import tempfile
import threading
import time
from collections.abc import Callable, Iterator, Mapping, Sequence
from pathlib import Path
from typing import IO
from unittest import mock

from assay.core import cache, git, jobserver, lending, paths, proc, testing
from assay.loop import bench, heavy

# The threads and the open descriptors of this process (has_waiter()).  The file `syscall` of a thread gives the number
# and the arguments of the system call in which the thread waits.
TASKS_DIRECTORY = Path("/proc/self/task")
DESCRIPTORS_DIRECTORY = Path("/proc/self/fd")
# The number of the system call flock(2) on each machine of the platform (has_waiter()).
FLOCK_CALLS = {"x86_64": 73, "aarch64": 32}
# The processes of churn_cases() that take and free locks, the files of each one, and the reads of the case.  With
# these counts, a check that reads /proc/locks missed the waiter in 110 to 158 of 1000 reads, in each of 12 runs.
CHURN_PROCESSES = 4
CHURN_FILES = 100
CHURN_READS = 1000
# A process that opens its files, marks that it is ready, and then takes and frees the lock of each file.  It stops
# when the case stops it, or when its parent ends and a different process becomes its parent.
CHURNER = """import fcntl, os, pathlib, sys
directory = pathlib.Path(sys.argv[1])
handles = [open(directory / f"{sys.argv[2]}-{index}", "a") for index in range(int(sys.argv[3]))]
(directory / f"{sys.argv[2]}.ready").touch()
while os.getppid() == int(sys.argv[4]):
    for handle in handles:
        fcntl.flock(handle, fcntl.LOCK_EX)
    for handle in handles:
        fcntl.flock(handle, fcntl.LOCK_UN)
"""
# The available memory of a lease of a case, which holds each job.
MUCH_MEMORY_GB = 1e6
# The workers of a lease of cap_cases(), each of which takes one slot, and the most ticks of the pump that the case
# waits for a lease to grow past its cap.  A lease of the gate grows in about two ticks.
CAP_WORKERS = 8
CAP_TICKS = 16
# The most time that a step of the case of the fair share waits for a state of the pool.  It is only the guard against
# a hang, and the verdict does not read a time.
STATE_LIMIT_S = 60.0
# A command of `loop heavy` that writes its pid to a file and waits for SIGINT.  It then makes its marker and ends.  The
# signal is blocked before the file exists, so no SIGINT comes too early.
CHILD = """import os, pathlib, signal, sys
signal.pthread_sigmask(signal.SIG_BLOCK, {signal.SIGINT})
pathlib.Path(sys.argv[1]).write_text(f"{os.getpid()}\\n")
if signal.sigtimedwait({signal.SIGINT}, 100) is not None:
    pathlib.Path(sys.argv[2]).touch()
"""
# A process that holds a lease of 4 jobs of a planted pool, writes the count of its slots to a file, and waits.  The
# newline ends the count, so a reader knows a file that holds no full count yet.
HOLDER = """import pathlib, sys, time
sys.path.insert(0, sys.argv[1])
from assay.loop import heavy
pool = heavy.Pool(pathlib.Path(sys.argv[2]), int(sys.argv[3]))
with heavy.leased(pathlib.Path(sys.argv[4]), 4, pool, lambda: 1e6) as share:
    pathlib.Path(sys.argv[5]).write_text(f"{share.lease.held}\\n")
    time.sleep(60)
"""


def reader(values: list[float | None]) -> heavy.Reader:
    """Return a reader of the available memory that gives the values in sequence, and then the last value."""
    remaining: Iterator[float | None] = iter(values)
    last: list[float | None] = [None]

    def read() -> float | None:
        """Give the next value."""
        last[0] = next(remaining, last[0])
        return last[0]

    return read


def jobs_in(free_gb: float, requested: int, gb_per_job: float = heavy.GB_PER_JOB) -> int:
    """Return the jobs of `gb_per_job` GB that `free_gb` GB less RESERVE_GB holds, from 1 to `requested`.

    The expectation of a case comes from the constants of heavy.py, so a new measure of the memory of a job changes
    no case.
    """
    return max(1, min(requested, math.floor((free_gb - heavy.RESERVE_GB) / gb_per_job)))


def memory_cases(expect: testing.Expect) -> None:
    """Hold the read of the available memory and the job count that the memory gives."""
    with tempfile.TemporaryDirectory(prefix="heavy-memory-") as scratch_text:
        scratch = Path(scratch_text)
        planted = scratch / "meminfo"
        no_group = scratch / "no-cgroup"
        planted.write_text("MemTotal:       33554432 kB\nMemAvailable:   16777216 kB\n", encoding="ascii")
        expect(
            "with no control group, the read gives the field MemAvailable in GB, and the ceiling the field MemTotal",
            heavy.available_gb(planted, no_group) == 16.0 and heavy.memory_ceiling_gb(planted, no_group) == 32.0,
        )
        planted.write_text("MemTotal:       33554432 kB\n", encoding="ascii")
        expect(
            "a file with no field MemAvailable, and a file that does not exist, give no value",
            heavy.available_gb(planted, no_group) is None and heavy.available_gb(scratch / "missing", no_group) is None,
        )
    counts = [
        heavy.jobs_for_memory(224, reader([14.0])),
        heavy.jobs_for_memory(224, reader([MUCH_MEMORY_GB])),
        heavy.jobs_for_memory(8, reader([MUCH_MEMORY_GB])),
        heavy.jobs_for_memory(224, reader([None])),
        heavy.jobs_for_memory(224, reader([1.0])),
    ]
    expect(
        f"the memory less RESERVE_GB gives one job for each GB_PER_JOB, with the count of the caller as the maximum, "
        f"no value gives the count of the caller, and memory below the reserve gives one job: {counts}",
        counts == [jobs_in(14.0, 224), 224, 8, 224, 1] and 1 < counts[0] < 224,
    )
    plain = heavy.Pool(Path("/nonexistent"), 64)
    larger_gb = 1.5 * heavy.GB_PER_JOB
    large = [
        heavy.jobs_for_memory(224, reader([14.0]), larger_gb),
        heavy.budget_jobs(plain, 0.0, 14.0, larger_gb, 224),
        heavy.budget_jobs(plain, 0.0, 14.0, heavy.GB_PER_JOB, 224),
        heavy.budget_jobs(plain, 0.0, None, larger_gb, 224),
    ]
    expect(
        f"a larger memory of each job gives fewer jobs and less room for a growth, and no free memory and no ceiling "
        f"give no limit: {large}",
        large == [jobs_in(14.0, 224, larger_gb), jobs_in(14.0, 224, larger_gb), jobs_in(14.0, 224), 224]
        and large[1] < large[2],
    )


def large_job_cases(expect: testing.Expect) -> None:
    """Hold a lease that gives the memory of one of its jobs: its cap, its most jobs and its line of the memory."""
    with tempfile.TemporaryDirectory(prefix="heavy-large-") as work_text:
        root = Path(work_text)
        pool = heavy.Pool(root / "slots", 64)
        shares: list[tuple[int, int]] = []

        def run(gb_per_job: float) -> None:
            """Hold a lease of 32 jobs with 20 GB of memory, and keep its cap and its jobs."""
            with heavy.leased(root, 32, pool, reader([20.0]), gb_per_job=gb_per_job) as share:
                if share is not None:
                    shares.append((share.lease.cap, share.jobs))

        larger_gb = 1.5 * heavy.GB_PER_JOB
        plain_jobs = jobs_in(20.0, 32)
        large_jobs = jobs_in(20.0, 32, larger_gb)
        large_line = f"memory: available 20.0 GB, {large_jobs} of 32 jobs, {large_jobs} at most, {larger_gb:.2f} GB"
        _, plain = testing.captured(lambda: run(heavy.GB_PER_JOB))
        _, large = testing.captured(lambda: run(larger_gb))
        expect(
            f"a lease with jobs of {larger_gb:.2f} GB in 20 GB of memory has the cap and the most jobs of that memory, "
            f"and its line gives the memory of one job, but a plain lease keeps its line: {shares}, {large.strip()!r}",
            shares == [(plain_jobs, plain_jobs), (large_jobs, large_jobs)]
            and large_jobs < plain_jobs
            and f"{large_line} for each job" in large
            and "for each job" not in plain,
        )


def command_cases(expect: testing.Expect) -> None:
    """Hold the memory of one job of a command: the largest row of the presets of the build directories it names."""
    with tempfile.TemporaryDirectory(prefix="heavy-command-") as work_text:
        root = Path(work_text) / "tree"
        root.mkdir()
        (root / heavy.PRESETS_FILE).write_text(
            '{"version": 6, "configurePresets": ['
            '{"name": "default", "binaryDir": "${sourceDir}/build"}, '
            '{"name": "vessel", "binaryDir": "${sourceDir}/build-vessel"}, '
            '{"name": "other", "binaryDir": "${sourceDir}/build-other"}]}\n',
            encoding="utf-8",
        )
        for name in ("build", "build-vessel", "build-other"):
            (root / name).mkdir()
            (root / name / heavy.CACHE_FILE).write_text("", encoding="utf-8")
        (root / "build-bare").mkdir()
        loose = Path(work_text) / "loose"
        loose.mkdir()
        (loose / heavy.CACHE_FILE).write_text("", encoding="utf-8")
        vessel = heavy.gb_per_job_of("vessel")
        cases = (
            ("a relative vessel build", ["cmake", "--build", "build-vessel"], vessel),
            ("an absolute vessel build", ["cmake", "--build", str(root / "build-vessel")], vessel),
            ("a test directory after =", ["ctest", "--test-dir=build"], heavy.gb_per_job_of("default")),
            ("two build directories", ["make", "-C", "build", "build-vessel"], vessel),
            ("a preset with no row", ["cmake", "--build", "build-other"], heavy.GB_PER_JOB),
            ("a directory with no cache", ["cmake", "--build", "build-bare"], heavy.GB_PER_JOB),
            ("a build with no presets file above it", ["cmake", "--build", str(loose)], heavy.GB_PER_JOB),
            ("a command with no build directory", ["true"], heavy.GB_PER_JOB),
        )
        for title, command, wanted in cases:
            value = heavy.command_gb_per_job(root, command)
            expect(f"the memory of one job of {title} is {wanted} GB: {value}", value == wanted)
    expect(f"a vessel job reserves more than a plain job: {vessel} GB", vessel > heavy.GB_PER_JOB)


def step_cases(expect: testing.Expect) -> None:
    """Hold the job count of a heavy step: one read of the memory, no wait, and one line of the memory."""
    with tempfile.TemporaryDirectory(prefix="heavy-step-") as root_text:
        root = Path(root_text)
        few = jobs_in(14.0, 224)
        cases = (
            (14.0, few, f"memory: available 14.0 GB, {few} of 224 jobs"),
            (MUCH_MEMORY_GB, 224, f"memory: available {MUCH_MEMORY_GB:.1f} GB, 224 of 224 jobs"),
            (None, 224, "so the step keeps 224 jobs"),
        )
        for value, expected, line in cases:
            reads: list[float | None] = []

            def read(value: float | None = value, reads: list[float | None] = reads) -> float | None:
                """Give the planted value, and keep each read."""
                reads.append(value)
                return value

            def step(read: heavy.Reader = read) -> int:
                """Run a heavy step with 224 jobs of the caller, and give the job count of the step."""
                with heavy.heavy_step(root, 224, read) as jobs:
                    return jobs

            jobs, printed = testing.captured(step)
            expect(
                f"with {value} GB of available memory and 224 jobs, the step reads the memory one time, does not "
                f"wait, and gives {expected} jobs: {jobs} jobs after {len(reads)} reads, {printed.strip()!r}",
                jobs == expected and len(reads) == 1 and printed.count("memory: ") == 1 and line in printed,
            )


def lock_cases(expect: testing.Expect) -> None:
    """Hold the position of the lock file and the exclusion of the lock."""
    with tempfile.TemporaryDirectory(prefix="heavy-lock-") as work_text:
        work = Path(work_text)
        main_tree = work / "main"
        main_tree.mkdir()
        git.init(main_tree)
        (main_tree / "file.txt").write_text("one\n", encoding="utf-8")
        git.commit_all(main_tree, "one")
        linked = work / "linked"
        git.run(main_tree, "worktree", "add", "-q", "--detach", str(linked))
        (main_tree / "sub").mkdir()
        expected = main_tree.resolve() / heavy.LOCK_FILE
        expect(
            "the main work tree, a directory of it and a linked work tree find the one lock of the main work tree",
            heavy.lock_path(main_tree) == expected
            and heavy.lock_path(main_tree / "sub") == expected
            and heavy.lock_path(linked) == expected,
        )
        outside = work / "outside"
        outside.mkdir()
        expect(
            "a directory outside a repository finds the lock in itself",
            heavy.lock_path(outside) == outside / heavy.LOCK_FILE,
        )
        held: list[bool] = []
        with (
            heavy.heavy_step(linked, 1, reader([32.0])),
            open(expected, "a", encoding="ascii") as other,
        ):
            try:
                fcntl.flock(other, fcntl.LOCK_EX | fcntl.LOCK_NB)
                held.append(False)
            except BlockingIOError:
                held.append(True)
        with open(expected, "a", encoding="ascii") as other:
            fcntl.flock(other, fcntl.LOCK_EX | fcntl.LOCK_NB)
            held.append(True)
        expect("a heavy step holds the lock exclusively, and the lock is free after the step", held == [True, True])
        expect(
            "the main work tree, a directory of it and a linked work tree find the one lock of a session of the gate",
            heavy.gate_path(linked) == main_tree.resolve() / heavy.GATE_FILE
            and heavy.gate_path(main_tree / "sub") == main_tree.resolve() / heavy.GATE_FILE,
        )


@contextlib.contextmanager
def nfs_locks() -> Iterator[None]:
    """Give flock(2) the rule of an NFS client for the block.

    An NFS client refuses a shared lock on a file that is not open for reads, and an exclusive lock on a file that is
    not open for writes, with EBADF.
    """
    real = fcntl.flock
    needed = {fcntl.LOCK_SH: (os.O_RDONLY, os.O_RDWR), fcntl.LOCK_EX: (os.O_WRONLY, os.O_RDWR)}

    def flock(handle: IO[str] | int, operation: int) -> None:
        """Take or free a lock, and refuse the open mode that NFS refuses."""
        access = fcntl.fcntl(handle, fcntl.F_GETFL) & os.O_ACCMODE
        if access not in needed.get(operation & ~fcntl.LOCK_NB, (access,)):
            raise OSError(errno.EBADF, os.strerror(errno.EBADF))
        real(handle, operation)

    with mock.patch.object(fcntl, "flock", flock):
        yield


def nfs_cases(expect: testing.Expect) -> None:
    """Hold the lock files of a host in a repository on NFS, which two hosts share."""
    expect(
        "the lock files of the heavy steps and of the cores stand in the directory of the host",
        all(
            os.uname().nodename in path.parts
            for path in (heavy.LOCK_FILE, heavy.GATE_FILE, heavy.TURN_FILE, bench.CORE_LOCK_DIR)
        ),
    )
    with tempfile.TemporaryDirectory(prefix="heavy-nfs-") as work_text, nfs_locks():
        work = Path(work_text)
        pool = heavy.Pool(work / "pool", 4)
        root = work / "root"
        root.mkdir()
        refused: list[str] = []

        def attempt(name: str, step: Callable[[], bool]) -> None:
            """Run one use of a lock, and keep its name when the use fails or NFS refuses its lock."""
            try:
                if not step():
                    refused.append(name)
            except OSError as error:
                refused.append(f"{name} ({error.strerror})")

        def lease() -> bool:
            """Hold a lease, and see the lock of the heavy steps held."""
            with heavy.leased(root, 1, pool, lambda: MUCH_MEMORY_GB) as share:
                return share is not None and heavy.is_held(heavy.lock_path(root))

        def session() -> bool:
            """Hold a session of the gate, and see its lock held."""
            with heavy.gate_session(root):
                return heavy.is_held(heavy.gate_path(root))

        def exclusive() -> bool:
            """Hold an exclusive heavy step, and see the lock free after it."""
            with heavy.heavy_step(root, 1, reader([32.0])):
                pass
            return is_free(heavy.lock_path(root))

        def core() -> bool:
            """Take the lock of a core in each mode."""
            for kind in (fcntl.LOCK_SH, fcntl.LOCK_EX):
                descriptor = bench.try_lock(work, 0, kind)
                if descriptor is None:
                    return False
                os.close(descriptor)
            return True

        def cached() -> bool:
            """Hold a cache in the shared mode."""
            with cache.shared_use(work):
                return True

        for name, step in (
            ("a lease", lease),
            ("a session of the gate", session),
            ("an exclusive step", exclusive),
            ("a core of a bench", core),
            ("a cache", cached),
        ):
            testing.captured(functools.partial(attempt, name, step))
        expect(f"an NFS client accepts each lock of the tool: {refused or 'none refused'}", not refused)


def is_free(path: Path) -> bool:
    """Tell if a different holder can take the exclusive lock of a file at this time."""
    return not heavy.is_held(path)


def wait_for_lock(condition: Callable[[], bool]) -> bool:
    """Wait in steps of 1 ms until a condition of a lock holds, and tell if it holds (the wait of assay.core.testing).

    A lock changes in less than 1 ms.  A step of 20 ms makes each case slower.
    """
    return testing.wait_until(condition, step_s=0.001)


def has_waiter(path: Path) -> bool:
    """Tell if a thread of this process waits in flock(2) on a file, from the system call of each thread.

    The file `syscall` of a thread that blocks in a system call gives the number of the call and its arguments.  The
    first argument of flock(2) is the descriptor, and the second one is the operation.  A thread waits on the file when
    it is in flock(2) with no LOCK_NB, and its descriptor names the device and the inode of the file.  The case holds a
    lock that conflicts, so the thread cannot leave the call, and the answer stays True until the case frees the lock.
    The check then proves a wait with no sleep.

    The check does not read /proc/locks.  The kernel gives that table in pieces of one page, and a different process can
    take or free a lock between two pieces.  The read then can miss the row of a waiter (churn_cases()).
    Complexity: O(threads of this process).
    """
    target = path.stat()
    number = str(FLOCK_CALLS[platform.machine()])
    for task in TASKS_DIRECTORY.iterdir():
        try:
            words = (task / "syscall").read_text(encoding="ascii").split()
        except FileNotFoundError, ProcessLookupError:
            continue
        if len(words) < 3 or words[0] != number or int(words[2], 16) & fcntl.LOCK_NB:
            continue
        try:
            found = (DESCRIPTORS_DIRECTORY / str(int(words[1], 16))).stat()
        except FileNotFoundError:
            continue
        if (found.st_dev, found.st_ino) == (target.st_dev, target.st_ino):
            return True
    return False


def churn_cases(expect: testing.Expect) -> None:
    """Hold has_waiter() while other processes take and free many locks: each read sees the waiter.

    The case holds an exclusive lock of a file, and a thread waits for the same lock.  CHURN_PROCESSES processes take
    and free the locks of CHURN_FILES files each, so the table of the locks of the kernel spans many pages and changes
    between two pieces of a read.  A parallel run of the suite gives the same churn.
    """
    with tempfile.TemporaryDirectory(prefix="heavy-churn-") as work_text:
        work = Path(work_text)
        target = work / "target.lock"
        names = [f"churn{index}" for index in range(CHURN_PROCESSES)]
        churners: list[proc.Running] = []
        try:
            for name in names:
                words = [str(work), name, str(CHURN_FILES), str(os.getpid())]
                command = proc.Command([sys.executable, "-S", "-B", "-c", CHURNER, *words], timeout_s=proc.QUICK_S)
                churners.append(proc.start(command))
            with open(target, "a", encoding="ascii") as holder, open(target, "a", encoding="ascii") as waiter_file:
                # The kernel keeps a list of the locks of each CPU, and /proc/locks gives the lists in the sequence of
                # the CPUs.  The lock of the holder goes into the list of the last CPU that this thread can use.  Each
                # lock that a churner frees then moves the row of the holder, and a read of /proc/locks can miss it.
                allowed = os.sched_getaffinity(0)
                os.sched_setaffinity(0, {max(allowed)})
                try:
                    fcntl.flock(holder, fcntl.LOCK_EX)
                finally:
                    os.sched_setaffinity(0, allowed)
                waiter = threading.Thread(target=fcntl.flock, args=(waiter_file, fcntl.LOCK_EX), daemon=True)
                waiter.start()
                is_waiting = wait_for_lock(lambda: has_waiter(target))
                is_churning = testing.wait_until(lambda: all((work / f"{name}.ready").is_file() for name in names))
                seen = sum(has_waiter(target) for _ in range(CHURN_READS))
                fcntl.flock(holder, fcntl.LOCK_UN)
                waiter.join(10.0)
                is_free_after = not has_waiter(target)
        finally:
            for churner in churners:
                churner.stop()
    expect(
        f"a thread that waits for a lock shows in each of {CHURN_READS} reads while {CHURN_PROCESSES} processes take "
        f"and free {CHURN_FILES} locks each, and it is gone after the lock is free: waiting {is_waiting}, churning "
        f"{is_churning}, seen in {seen} reads, gone {is_free_after}",
        is_waiting and is_churning and seen == CHURN_READS and is_free_after,
    )


def gate_cases(expect: testing.Expect) -> None:
    """Hold a session of the gate: a step of the gate goes first, and each other step waits."""
    with tempfile.TemporaryDirectory(prefix="heavy-gate-") as work_text:
        root = Path(work_text)
        entered = threading.Event()
        # The check after the lock found a session: the step held the lock of the heavy steps at that time.
        found_session = threading.Event()

        def is_session(gate_handle: IO[str]) -> bool:
            """Tell if a session runs, as the step does after it gets the lock, and mark a session that runs."""
            is_running = heavy.is_gate_running(gate_handle)
            if is_running:
                found_session.set()
            return is_running

        def other_step() -> None:
            """Run a heavy step that is not a step of the gate, and mark the entry into its block."""
            with heavy.heavy_step(root, 1, reader([32.0]), is_session=is_session):
                entered.set()

        with heavy.gate_session(root):
            with heavy.heavy_step(root, 1, reader([32.0]), is_gate_step=True):
                expect("a step of the gate takes the lock while its session runs", not is_free(heavy.lock_path(root)))
            worker = threading.Thread(target=other_step, daemon=True)
            worker.start()
            expect(
                "a different step waits while a session of the gate runs, and it holds no lock of the heavy steps",
                wait_for_lock(lambda: has_waiter(heavy.gate_path(root)))
                and not entered.is_set()
                and is_free(heavy.lock_path(root)),
            )
        worker.join(10.0)
        expect("the step goes on after the session ends", entered.is_set())
        entered.clear()
        with open(heavy.lock_path(root), "a", encoding="ascii") as busy:
            fcntl.flock(busy, fcntl.LOCK_EX)
            worker = threading.Thread(target=other_step, daemon=True)
            worker.start()
            expect(
                "a step waits for the lock of a step that runs",
                wait_for_lock(lambda: has_waiter(heavy.lock_path(root))) and not entered.is_set(),
            )
            with heavy.gate_session(root):
                fcntl.flock(busy, fcntl.LOCK_UN)
                parts = {
                    "finds the session": found_session.wait(10.0),
                    "frees the lock": wait_for_lock(lambda: is_free(heavy.lock_path(root))),
                    "waits": wait_for_lock(lambda: has_waiter(heavy.gate_path(root))),
                    "stays out of its block": not entered.is_set(),
                }
                expect(
                    "a step that gets the lock after a session started finds the session, frees the lock for the "
                    f"gate, and waits: {parts}",
                    all(parts.values()),
                )
            worker.join(10.0)
        expect("that step goes on after the session ends", entered.is_set())


class PlantedClock:
    """A clock that only the waits of a window move, so a case of a bound takes no time.

    `at` maps a time of the clock to an action, which runs one time in the wait that passes that time.  `turnstile`
    keeps, for each wait, whether the turnstile of the heavy steps was free.
    """

    def __init__(self, root: Path, at: dict[float, Callable[[], None]] | None = None) -> None:
        """Start at 0 with the actions of the case."""
        self.now = 0.0
        self.at = dict(at or {})
        self.path = heavy.turn_path(root)
        self.turnstile: list[bool] = []

    def read(self) -> float:
        """Give the time of the clock."""
        return self.now

    def pause(self, seconds: float) -> None:
        """Move the clock, and run each action whose time it passes."""
        self.turnstile.append(is_free(self.path))
        self.now += seconds
        for moment in [moment for moment in self.at if moment <= self.now]:
            self.at.pop(moment)()


def window_cases(expect: testing.Expect) -> None:
    """Hold the quiet window: it waits for the gate with nothing held, it drains the leases, and it has two bounds."""
    bounds = heavy.WindowBounds(wait_s=100.0, drain_s=20.0)

    def opened(root: Path, clock: PlantedClock) -> str:
        """Take a window on a planted clock, and give "held" when its block holds the lock, or the refusal."""
        pool = heavy.Pool(root / "slots", 4)
        try:
            with heavy.quiet_window(root, bounds, pool, clock.pause, clock.read):
                return "open" if is_free(heavy.lock_path(root)) else "held"
        except heavy.WindowRefused as refusal:
            return str(refusal)

    with tempfile.TemporaryDirectory(prefix="heavy-window-") as root_text:
        root = Path(root_text)
        clock = PlantedClock(root)
        found = opened(root, clock)
        expect(
            f"on a free host the window starts at once, holds the lock, and frees it after the block: {found!r}",
            found == "held" and clock.now == 0.0 and is_free(heavy.lock_path(root)) and is_free(heavy.turn_path(root)),
        )

        with heavy.gate_session(root):
            clock = PlantedClock(root)
            found = opened(root, clock)
        expect(
            f"a session of the gate that does not end refuses the window at its wait, and each lease can start in that "
            f"time: {found!r} at {clock.now:g} s",
            "session of the gate" in found and clock.now == bounds.wait_s and all(clock.turnstile),
        )

        with open(heavy.lock_path(root), "a", encoding="ascii") as lease:
            fcntl.flock(lease, fcntl.LOCK_SH)
            clock = PlantedClock(root)
            found = opened(root, clock)
            expect(
                f"a lease that does not end refuses the window at its drain, no new lease starts in the drain, and the "
                f"refusal holds nothing: {found!r} at {clock.now:g} s",
                "did not end in the drain" in found
                and clock.now == bounds.drain_s
                and not any(clock.turnstile)
                and is_free(heavy.turn_path(root)),
            )
            clock = PlantedClock(root, {5.0: lambda: fcntl.flock(lease, fcntl.LOCK_UN)})
            found = opened(root, clock)
            expect(
                f"a lease that ends in the drain gives the window its start: {found!r} at {clock.now:g} s",
                found == "held" and clock.now == 5.0,
            )

            fcntl.flock(lease, fcntl.LOCK_SH)
            session = heavy.gate_session(root)

            def end_session() -> None:
                """End the session and the lease."""
                session.__exit__(None, None, None)
                fcntl.flock(lease, fcntl.LOCK_UN)

            clock = PlantedClock(root, {5.0: lambda: session.__enter__(), 50.0: end_session})
            found = opened(root, clock)
            waits = clock.turnstile
            expect(
                f"a session that starts in the drain gets the turnstile back until its end, and the window starts "
                f"after it: {found!r} at {clock.now:g} s",
                found == "held" and clock.now == 50.0 and not any(waits[:20]) and all(waits[20:]),
            )

        raised = False
        try:
            with heavy.quiet_window(root, bounds, heavy.Pool(root / "slots", 4)):
                raise ValueError("the bench failed")
        except ValueError:
            raised = True
        expect("a block that fails frees the window", raised and is_free(heavy.lock_path(root)))


def watch_cases(expect: testing.Expect) -> None:
    """Hold the watch for a session of the gate, and the mark of a step that holds the whole host."""
    with tempfile.TemporaryDirectory(prefix="heavy-watch-") as root_text:
        root = Path(root_text)
        stop = threading.Event()
        with heavy.gate_watch(root, stop) as came:
            is_quiet = not stop.wait(3 * heavy.GATE_WATCH_S) and not came.is_set()
            with heavy.gate_session(root):
                is_seen = stop.wait(10.0) and came.is_set()
        expect("the watch sets its events when a session of the gate starts, and not before", is_quiet and is_seen)

        # A different process that looks for a session holds the same lock for a moment.
        answers = [True, False, False, True, True]
        stop = threading.Event()
        seen: list[int] = []

        def planted(_handle: IO[str]) -> bool:
            """Give the next planted answer, and note how many the watch took when it set the event."""
            seen.append(len(seen))
            return answers[len(seen) - 1] if len(seen) <= len(answers) else True

        with mock.patch.object(heavy, "is_gate_running", planted), heavy.gate_watch(root, stop):
            stop.wait(10.0)
        expect(f"one short look of a different process is no session: {len(seen)} looks", len(seen) == len(answers))

        with testing.environment_variable(heavy.STEP_VARIABLE, heavy.HOST_STEP_VALUE):
            alone = heavy.is_host_step(root)
            with heavy.heavy_lock(root):
                held = heavy.is_host_step(root)
        with testing.environment_variable(heavy.STEP_VARIABLE, heavy.STEP_VALUE), heavy.heavy_lock(root):
            leased = heavy.is_host_step(root)
        expect(
            f"a step has the whole host with its mark and the held lock alone: {alone} {held} {leased}",
            not alone and held and not leased,
        )


def exit_cases(expect: testing.Expect) -> None:
    """Hold the exit of a command and the usage errors of the command line."""
    command = proc.Command(["true"], timeout_s=1.0)
    signalled = proc.Completed(command, 9, b"", b"", 0.0, 0.0, 0.0, 0)
    exited = proc.Completed(command, 3 << 8, b"", b"", 0.0, 0.0, 0.0, 0)
    expect(
        "a command that ends on a signal gives 128 plus the signal, and an exit gives its status",
        heavy.exit_of(signalled) == heavy.SIGNAL_EXIT_BASE + 9 and heavy.exit_of(exited) == 3,
    )
    for name, words in (("no --", ["true"]), ("no command after --", ["--"])):

        def run(words: list[str] = words) -> int:
            """Run the command line of the case."""
            return heavy.main(words)

        status, _ = testing.captured(run)
        expect(f"the command line with {name} is a usage error", status == 2)


@contextlib.contextmanager
def heavy_with_child(work: Path, *extra: str) -> Iterator[tuple[proc.Running, int, Path]]:
    """Run `loop heavy` with CHILD as its command, and give the Running, the pid of the child and its marker.

    The words of `extra` go to the child, which does not read them.  The end of the block ends each process that
    still runs.  A child that does not start in time gives the pid 0.
    """
    ready, marker = work / "child.pid", work / "child.interrupted"
    for path in (ready, marker):
        path.unlink(missing_ok=True)
    words = [sys.executable, "-S", "-B", str(paths.REPO_ROOT / "utils/bin/loop"), "heavy", "-C", str(work), "-j", "1"]
    command = [sys.executable, "-S", "-B", "-c", CHILD, str(ready), str(marker), *extra]
    environment = proc.environment({heavy.POOL_VARIABLE: str(work / "slots")})
    environment.pop(heavy.BUILD_LOCKS_VARIABLE, None)
    # A captured output would keep the wait open until the child ends, because the child holds the pipe too.
    running = proc.start(
        proc.Command(
            [*words, "--", *command],
            timeout_s=proc.QUICK_S,
            env=environment,
            stdout=proc.Output.DISCARD,
            stderr=proc.Output.DISCARD,
        )
    )
    is_ready = testing.wait_until(lambda: ready.is_file() and ready.read_text(encoding="ascii").endswith("\n"), 60.0)
    child = int(ready.read_text(encoding="ascii")) if is_ready else 0
    try:
        yield running, child, marker
    finally:
        for pid in (running.pid, child):
            if pid:
                with contextlib.suppress(ProcessLookupError):
                    os.kill(pid, signal.SIGKILL)
        with contextlib.suppress(proc.ToolFailed):
            running.wait()


def stop_cases(expect: testing.Expect) -> None:
    """Hold the stop of `loop heavy`: a signal to it interrupts its command, and no process of the command goes on."""
    with tempfile.TemporaryDirectory(prefix="heavy-stop-") as work_text:
        work = Path(work_text)
        for number in heavy.STOP_SIGNALS:
            with heavy_with_child(work) as (running, child, marker):
                os.kill(running.pid, number)
                has_ended = child != 0 and testing.is_gone(child, 30.0)
                status = running.wait().exit
                expect(
                    f"{number.name} of loop heavy interrupts its command, which ends first: exit {status}",
                    has_ended and marker.is_file() and status == heavy.SIGNAL_EXIT_BASE + number,
                )


def build_directory_cases(expect: testing.Expect) -> None:
    """Hold the build directories that a command names (the lock of a build directory)."""
    with tempfile.TemporaryDirectory(prefix="heavy-build-") as work_text:
        work = Path(work_text).resolve()
        for name in ("build", "build-tsan"):
            (work / name).mkdir()
            (work / name / heavy.CACHE_FILE).touch()
        both = [work / "build", work / "build-tsan"]
        shell_text = "cmake --build 'build-tsan'; cmake --build build"
        cases: tuple[tuple[str, list[str], list[Path]], ...] = (
            ("cmake --build with a relative path", ["cmake", "--build", "build"], both[:1]),
            ("cmake --build with an absolute path", ["/x/cmake", "--build", str(both[1]), "--target", "all"], both[1:]),
            ("ninja -C", ["ninja", "-C", "build"], both[:1]),
            ("a text for a shell with two builds", ["bash", "-c", shell_text], both),
            ("a directory with no cache file", ["cmake", "--build", "."], []),
            ("a run of ctest", ["ctest", "--test-dir", "build", "-C", "Debug"], []),
        )
        for name, command, wanted in cases:
            expect(f"{name} names the right build directories", heavy.build_directories(work, command) == wanted)


def build_lock_cases(expect: testing.Expect) -> None:
    """Hold the lock of a build directory: one build at a time, also after the end of `loop heavy` on SIGKILL."""
    with tempfile.TemporaryDirectory(prefix="heavy-lock-") as work_text:
        work = Path(work_text).resolve()
        build = work / "build"
        build.mkdir()
        (build / heavy.CACHE_FILE).touch()
        lock_file = build / heavy.BUILD_LOCK_NAME

        def is_second_refused() -> bool:
            """Ask for the lock with a stop event that is set, and tell if the block got None."""
            stop = threading.Event()
            stop.set()
            with heavy.build_lock([build], stop, environment={}) as second:
                return second is None

        with heavy.build_lock([build], environment={}) as first:
            is_refused, text = testing.captured(is_second_refused)
            names = first.variables if first is not None else {}
            expect(
                "a second build of one directory waits, and its line names the directory and the process",
                is_refused and str(build) in text and str(os.getpid()) in text,
            )
            expect(
                "a build inside the command of a holder takes no second lock",
                names == {heavy.BUILD_LOCKS_VARIABLE: str(build)} and nested_descriptors(build, names) == (),
            )
        expect("the end of a build frees its lock", not heavy.is_held(lock_file) and not is_second_refused())

        with heavy_with_child(work, "--build", str(build)) as (running, child, _marker):
            is_held = heavy.is_held(lock_file)
            os.kill(running.pid, signal.SIGKILL)
            with contextlib.suppress(proc.ToolFailed):
                running.wait()
            is_kept = child != 0 and heavy.is_held(lock_file)
            if child:
                os.kill(child, signal.SIGKILL)
            expect(
                "after SIGKILL of loop heavy, the lock lives as long as the command that goes on",
                is_held and is_kept and testing.wait_until(lambda: not heavy.is_held(lock_file), 30.0),
            )


def nested_descriptors(build: Path, environment: dict[str, str]) -> tuple[int, ...] | None:
    """Return the descriptors of the lock of a build whose parent gives an environment, or None with no lock."""
    with heavy.build_lock([build], environment=environment) as nested:
        return None if nested is None else nested.descriptors


def locked_slots(pool: heavy.Pool) -> int:
    """Return the count of the slot files of a pool that a lock of flock(2) holds at this time."""
    return sum(heavy.is_held(pool.directory / f"{index:0{heavy.SLOT_WIDTH}d}") for index in range(pool.size))


def captured_lease(
    root: Path, want: int, pool: heavy.Pool, body: Callable[[heavy.Share], object], is_capped: bool = False
) -> object:
    """Run the body in a lease with much memory, with the line of the memory captured, and give its result."""

    def run() -> object:
        """Hold the lease for the body."""
        with heavy.leased(root, want, pool, reader([MUCH_MEMORY_GB]), is_capped=is_capped) as share:
            return None if share is None else body(share)

    result, _ = testing.captured(run)
    return result


def lease_cases(expect: testing.Expect) -> None:
    """Hold a lease: its cap, its slots in the pool, its growth while its job uses each slot, and its idle return."""
    with tempfile.TemporaryDirectory(prefix="heavy-lease-") as work_text:
        root = Path(work_text)
        pool = heavy.Pool(root / "slots", 6)

        def first(share: heavy.Share) -> tuple[str, int, int, int]:
            """Hold a second lease in the first one, and give the cap, the slots and the locked files."""
            inner = captured_lease(root, 6, pool, lambda other: other.lease.held)
            return share.server.makeflags, share.lease.held, int(str(inner)), locked_slots(pool)

        first_result = captured_lease(root, 10, pool, first)
        flags, held, inner, locked = first_result if isinstance(first_result, tuple) else ("", 0, 0, -1)
        expect(
            f"a lease of 10 jobs in a pool of 6 slots has the cap 6, starts with at most START_SLOTS slots, and a "
            f"second lease gets only the free slots: {first_result}",
            flags.startswith("-j6 --jobserver-auth=fifo:")
            and 1 <= held <= heavy.START_SLOTS
            and 1 <= inner <= pool.size - held
            and locked == held,
        )
        expect("the slots of a lease are free after its block", locked_slots(pool) == 0)

        def grown(share: heavy.Share) -> tuple[int, int, int]:
            """Take each token that the lease gives, then give each one back, and give the slots at each point."""
            taken: list[jobserver.Slot] = []
            deadline = time.monotonic() + 10.0
            while len(taken) < share.jobs and time.monotonic() < deadline:
                slot = share.client.try_take()
                if slot is None:
                    time.sleep(0.01)
                    continue
                taken.append(slot)
            full = share.lease.held
            for slot in taken:
                share.client.give(slot)
            testing.wait_until(lambda: share.lease.held == 1, limit_s=10.0)
            return len(taken), full, share.lease.held

        grown_result = captured_lease(root, 6, pool, grown)
        expect(
            f"a job that uses each slot makes its lease grow to the cap, and the idle tokens go back to the pool "
            f"after IDLE_TICKS ticks, with one slot as the minimum: (jobs taken, slots full, slots idle) "
            f"{grown_result}",
            grown_result == (6, 6, 1),
        )
        capped_result = captured_lease(root, 3, pool, grown, is_capped=True)
        loose_result = captured_lease(root, 3, pool, grown)
        expect(
            f"a capped lease of 3 jobs in a pool of 6 slots never grows past its cap, and a lease with no cap grows to "
            f"the pool while no other lease waits: (jobs taken, slots full, slots idle) {capped_result} and "
            f"{loose_result}",
            capped_result == (3, 3, 1) and loose_result == (6, 6, 1),
        )

        def placed() -> tuple[int, int, int]:
            """Take no token of a lease of a placed build, and give its slots early, after a pause and in its tests."""
            wide = heavy.Pool(root / "wide", int(12 / heavy.PLACED_PART))
            with heavy.leased(root, 8, wide, reader([MUCH_MEMORY_GB]), is_placed=True) as share:
                if share is None:
                    return 0, 0, 0
                testing.wait_until(lambda: share.lease.held == 12, limit_s=10.0)
                early = share.lease.held
                time.sleep((heavy.IDLE_TICKS + 4) * heavy.TICK_S)
                late = share.lease.held
                share.lease.set_gb_per_job(heavy.GB_PER_JOB)
                testing.wait_until(lambda: share.lease.held == 1, limit_s=10.0)
                return early, late, share.lease.held

        placed_result, _ = testing.captured(placed)
        expect(
            f"a build whose compiles the farm places takes its part of the pool, also above its cap, and it keeps the "
            f"idle slots until its tests start: {placed_result}",
            placed_result == (12, 12, 1),
        )
        (root / "kept").mkdir()
        kept = heavy.Lease(heavy.Pool(root / "kept", 40), 8, True)
        kept.least = 30
        kept.take(30)
        rival = heavy.Demand(weight=2, waiting_gate=1, waiting_other=0, peers_below_fair=1, share_size=40, hungry=1)
        expect(
            f"such a lease keeps its {kept.held} slots above its cap and its fair share while another lease waits",
            kept.held == 30 and heavy.pulled_count(kept, rival, 30, 0) == 0 and not heavy.must_give_back(kept, rival),
        )
        kept.give(30)


def kill_cases(expect: testing.Expect) -> None:
    """Hold the end of a holder on SIGKILL: the kernel frees each slot of its lease (the pool)."""
    with tempfile.TemporaryDirectory(prefix="heavy-kill-") as work_text:
        root = Path(work_text)
        pool = heavy.Pool(root / "slots", 6)
        marker = root / "held.txt"
        words = [str(paths.REPO_ROOT / "utils"), str(pool.directory), str(pool.size), str(root), str(marker)]
        command = proc.Command([sys.executable, "-S", "-B", "-c", HOLDER, *words], timeout_s=proc.QUICK_S)
        running = proc.start(command)
        is_ready = testing.wait_until(
            lambda: marker.is_file() and marker.read_text(encoding="ascii").endswith("\n"), limit_s=20.0
        )
        held = int(marker.read_text(encoding="ascii")) if is_ready else -1
        locked = locked_slots(pool)
        os.kill(running.pid, signal.SIGKILL)
        with contextlib.suppress(proc.ToolFailed):
            running.wait()
        expect(
            f"a process with a lease holds its slots, and SIGKILL frees each of them: {held} held, {locked} locked "
            f"before, {locked_slots(pool)} after",
            held >= 1 and locked == held and locked_slots(pool) == 0,
        )


class HeldJob:
    """A lease of the size of the pool in a thread of its own, whose workers each take one slot and hold it (the pool).

    The case sets the count of the workers.  A worker holds its slot until the case stops it, so the lease has no idle
    token apart from the tokens of the stopped workers.  The pump then never sees a token that is idle only because the
    host gave the thread of a worker no CPU.
    """

    def __init__(self, root: Path, pool: heavy.Pool, workers: int) -> None:
        """Keep the root, the pool and the count of the first workers.  The case starts the thread."""
        self.root = root
        self.pool = pool
        self.first_workers = workers
        self.share: heavy.Share | None = None
        self.is_ready = threading.Event()
        self.finish = threading.Event()
        self.workers: list[tuple[threading.Event, threading.Thread]] = []
        self.thread = threading.Thread(target=self.run)

    def run(self) -> None:
        """Hold the lease, start the first workers at once, and keep the lease until the case sets the finish event."""
        with heavy.leased(self.root, self.pool.size, self.pool, reader([MUCH_MEMORY_GB])) as share:
            if share is not None:
                self.share = share
                self.set_workers(self.first_workers)
                self.is_ready.set()
                self.finish.wait()
                self.set_workers(0)
        self.is_ready.set()

    @property
    def held(self) -> int:
        """The slots of the lease at this time, or 0 before the lease holds a slot."""
        return 0 if self.share is None else self.share.lease.held

    def set_workers(self, count: int) -> None:
        """Stop the last workers, or start new ones, until `count` workers hold a slot or wait for one.

        The thread of the job calls it at its start and at its end, and the case calls it between them.
        """
        while len(self.workers) > count:
            stop, thread = self.workers.pop()
            stop.set()
            thread.join()
        while len(self.workers) < count and self.share is not None:
            stop = threading.Event()
            thread = threading.Thread(target=held_until, args=(self.share.client, stop))
            thread.start()
            self.workers.append((stop, thread))


def fair_cases(expect: testing.Expect) -> None:
    """Hold the fair share of the pool: a lease gives its idle tokens above its share to a hungry lease (the pool).

    Job A starts alone with a worker for each slot of a pool of 8, and it takes each slot.  Job B then waits for its
    first slot, a hungry lease below its fair share of 4.  Job A stops half of its workers, so it holds idle tokens
    above its share.  Job A gives them back, job B takes the free slots, and each job holds approximately its share.
    Job A keeps one slot above its share when a stopped worker held its implicit slot, which is no token of the FIFO.
    Each step waits for a state of the pool and not for a time, and STATE_LIMIT_S is only the guard against a hang.  A
    worker holds its slot, so a host at a high load gives the pump no idle token, and the state then stays.
    """
    with tempfile.TemporaryDirectory(prefix="heavy-fair-") as work_text:
        root = Path(work_text)
        pool = heavy.Pool(root / "slots", 8)
        fair = pool.size // 2
        first = HeldJob(root, pool, pool.size)
        second = HeldJob(root, pool, pool.size)
        samples: list[tuple[int, int]] = []
        steps: list[bool] = []

        def sampled() -> tuple[int, int]:
            """Give the slots of the two jobs at this time, and keep them."""
            sample = (first.held, second.held)
            samples.append(sample)
            return sample

        def is_shared() -> bool:
            """Tell if the jobs hold each slot of the pool, and each one its fair share with one slot more or less."""
            held_a, held_b = sampled()
            return held_a + held_b == pool.size and held_a <= fair + 1 and held_b >= fair - 1

        def peers_below_fair() -> int:
            """Give the hungry leases below their fair share that job A sees."""
            share = first.share
            return 0 if share is None else share.lease.demand().peers_below_fair

        def run() -> None:
            """Run the steps of the case, and end the two jobs."""
            first.thread.start()
            steps.append(first.is_ready.wait(STATE_LIMIT_S))
            steps.append(testing.wait_until(lambda: sampled()[0] == pool.size, limit_s=STATE_LIMIT_S))
            second.thread.start()
            steps.append(testing.wait_until(lambda: peers_below_fair() == 1, limit_s=STATE_LIMIT_S))
            first.set_workers(fair)
            steps.append(testing.wait_until(is_shared, limit_s=STATE_LIMIT_S))
            # Four ticks of each pump: the state stays, because no worker gives a slot back.
            time.sleep(4 * heavy.TICK_S)
            steps.append(is_shared())
            first.finish.set()
            second.finish.set()
            first.thread.join()
            second.thread.join()

        testing.captured(run)
        expect(
            f"a lease that took each slot gives its idle tokens above its fair share to a hungry lease, and the two "
            f"jobs then hold approximately half of the pool each: the steps {steps}, the last samples (a, b) "
            f"{samples[-5:]}",
            steps == [True] * 5 and all(held_a + held_b <= pool.size for held_a, held_b in samples),
        )


def weight_cases(expect: testing.Expect) -> None:
    """Hold the weight: the fair share of a lease is the pool times its weight over the sum of the weights of its class.

    Three hungry leases of the gate share a pool of 12: one of the weight 2 and two of the weight 1.  The fair share of
    the first is 6 slots, and of each other one 3.  The case calls the pump counts on the markers, with no time.
    """
    with tempfile.TemporaryDirectory(prefix="heavy-weight-") as work_text:
        pool = heavy.Pool(Path(work_text) / "slots", 12)
        pool.directory.mkdir()
        heavy_lease = heavy.Lease(pool, 12, True, weight=2)
        light = heavy.Lease(pool, 12, True)
        other = heavy.Lease(pool, 12, True)
        leases = (heavy_lease, light, other)
        old_marker = pool.directory / heavy.LEASES_NAME / f"old{heavy.MARKER_SUFFIX}"
        try:
            for lease in leases:
                lease.register()
                lease.take(1)
                lease.hungry = True
            heavy_lease.take(2)
            for lease in leases:
                lease.mark()
            grown = heavy.grown_count(heavy_lease, heavy_lease.demand(), pool.size)
            heavy_lease.take(2)
            heavy_lease.mark()
            seen_below = light.demand().peers_below_fair
            heavy_lease.take(3)
            heavy_lease.mark()
            pulled = heavy.pulled_count(heavy_lease, heavy_lease.demand(), heavy_lease.held, 0)
            with open(old_marker, "w", encoding="ascii") as handle:
                fcntl.flock(handle, fcntl.LOCK_EX)
                handle.write("     1     12 hungry 1\n")
                handle.flush()
                with_old = heavy_lease.demand()
            weights = sorted(
                words[4]
                for path in old_marker.parent.glob(f"*{heavy.MARKER_SUFFIX}")
                if len(words := path.read_text(encoding="ascii").split()) == 6
            )
        finally:
            for lease in leases:
                lease.close()
        expect(
            f"a lease of the weight 2 among two leases of the weight 1 grows to its share of 6 of 12 slots, a peer sees "
            f"it below its share at 5 slots, and at 8 slots it gives the idle tokens above 6: it grows by {grown}, the "
            f"peer sees {seen_below} leases below their share, and it gives {pulled}",
            grown == 3 and seen_below == 2 and pulled == 2,
        )
        expect(
            f"each marker holds the weight of its lease, and a marker that does not read as numbers counts as a lease "
            f"of the weight 1 that does not wait: the weights {weights}, the sum {with_old.weight} and the waiting leases "
            f"{with_old.waiting_gate}",
            weights == ["1", "1", "2"] and with_old.weight == 5 and with_old.waiting_gate == 2,
        )


def limited_share_cases(expect: testing.Expect) -> None:
    """Hold the fair share of a pool that the memory or the load stops far below its size (Lease.shared_slots()).

    Three hungry leases hold 10, 1 and 1 of 64 slots.  In the first part, the ceiling of the memory gives 12 jobs.  In
    the second part, the pool has no ceiling, and the host has no room.  So the leases share 12 slots, and the fair
    share is 4.  The large lease then gives back the slots above 4, and a small one grows only to 4.  The leases of the
    gate share each slot of the pool in the two parts, and in the first part they also share the memory, so their fair
    share there is 4 too.  The case calls the pump counts on the markers, with no time.
    """
    ceiling_gb = heavy.RESERVE_GB + 12 * heavy.GB_PER_JOB + 0.5
    for part, ceiling, room in (("the memory", ceiling_gb, None), ("the load", None, 0)):
        for is_gate, share_size in ((False, 12), (True, 64)):
            with tempfile.TemporaryDirectory(prefix="heavy-limited-") as work_text:
                pool = heavy.Pool(Path(work_text) / "slots", 64, ceiling)
                pool.directory.mkdir()
                large, small, other = (heavy.Lease(pool, 32, is_gate) for _ in range(3))
                try:
                    for lease, count in ((large, 10), (small, 1), (other, 1)):
                        lease.register()
                        lease.take(count)
                        lease.mark()
                    demand = large.demand(room)
                    pulled = heavy.pulled_count(large, demand, large.held, 0)
                    is_giving = heavy.must_give_back(large, demand)
                    small.take(2)
                    small.mark()
                    grown = heavy.grown_count(small, small.demand(room), 32)
                finally:
                    for lease in (large, small, other):
                        lease.close()
            who = "of the gate" if is_gate else "of commands"
            wanted = (share_size, 0, False, 3) if is_gate and ceiling is None else (share_size, 6, True, 1)
            expect(
                f"when {part} stops the pool of 64 at 12 slots, three leases {who} share {share_size} slots: the lease "
                f"of 10 slots gives {pulled} idle tokens, it waits for more: {is_giving}, and a lease of 3 slots grows "
                f"by {grown}",
                (demand.share_size, pulled, is_giving, grown) == wanted,
            )


def busy_share_cases(expect: testing.Expect) -> None:
    """Hold the share of a late lease beside a lease whose job takes each token again at once (must_give_back()).

    The memory gives 8 jobs of a pool of 64 slots.  The first lease has 16 workers, each of which does one short job
    after the other, as a ninja with a long queue does, so no token stays idle.  It takes the 8 slots.  A second lease
    of the same kind then starts.  It must get its first slot, and then at least 3 of the 8 slots.  Each step waits for
    a state of the pool and not for a time, and STATE_LIMIT_S is only the guard against a hang.
    """
    jobs = 8
    finish = threading.Event()
    shares: dict[str, heavy.Share] = {}

    def do_jobs(share: heavy.Share) -> None:
        """Take a slot for one short job after the other until the end of the case."""
        while not finish.is_set():
            with share.client.held(finish) as is_held:
                if is_held:
                    time.sleep(0.02)

    def hold_lease(name: str, root: Path, pool: heavy.Pool) -> None:
        """Hold one lease with its workers until the end of the case."""
        with heavy.leased(root, 32, pool, reader([MUCH_MEMORY_GB]), stop=finish) as share:
            if share is None:
                return
            shares[name] = share
            workers = [threading.Thread(target=do_jobs, args=(share,)) for _ in range(2 * jobs)]
            for worker in workers:
                worker.start()
            for worker in workers:
                worker.join()

    def held_by(name: str) -> int:
        """Return the slots of a lease at this time, or 0 before it holds one."""
        return shares[name].lease.held if name in shares else 0

    with tempfile.TemporaryDirectory(prefix="heavy-busy-") as work_text:
        root = Path(work_text)
        ceiling_gb = heavy.RESERVE_GB + jobs * heavy.GB_PER_JOB + 0.5
        pool = heavy.Pool(root / "slots", 64, ceiling_gb)
        leases = {name: threading.Thread(target=hold_lease, args=(name, root, pool)) for name in ("first", "second")}
        steps: list[bool] = []

        def run() -> None:
            """Start the two leases one after the other, wait for the states, and end them."""
            try:
                leases["first"].start()
                steps.append(testing.wait_until(lambda: held_by("first") == jobs, limit_s=STATE_LIMIT_S))
                leases["second"].start()
                steps.append(testing.wait_until(lambda: held_by("second") >= jobs // 2 - 1, limit_s=STATE_LIMIT_S))
            finally:
                finish.set()
                for thread in leases.values():
                    if thread.ident is not None:
                        thread.join()

        testing.captured(run)
    expect(
        f"a lease whose job takes each token again at once gives slots to a late lease, when the memory gives no more "
        f"than the {jobs} slots that it holds: the steps {steps}",
        steps == [True, True],
    )


def gate_first_cases(expect: testing.Expect) -> None:
    """Hold the priority of the gate in the pump counts: a different lease that waits does not hold a lease of the gate.

    A lease of the gate with the cap 4 holds 8 of 16 slots and is hungry.  A different lease with the cap 8 holds 2
    slots and is hungry, so it waits.  The case calls the pump counts on the markers, with no time.
    """
    with tempfile.TemporaryDirectory(prefix="heavy-gate-first-") as work_text:
        pool = heavy.Pool(Path(work_text) / "slots", 16)
        pool.directory.mkdir()
        gate_lease = heavy.Lease(pool, 4, True)
        other = heavy.Lease(pool, 8, False)
        try:
            for lease, count in ((gate_lease, 8), (other, 2)):
                lease.register()
                lease.take(count)
                lease.hungry = True
                lease.mark()
            gate_demand = gate_lease.demand()
            grown = heavy.grown_count(gate_lease, gate_demand, pool.size)
            given = heavy.pulled_count(gate_lease, gate_demand, 4, 0)
            other_demand = other.demand()
            other_grown = heavy.grown_count(other, other_demand, pool.size)
            other_given = heavy.pulled_count(other, other_demand, 1, 0)
            gate_lease.hungry = False
            gate_lease.mark()
            after_grown = heavy.grown_count(other, other.demand(), pool.size)
        finally:
            gate_lease.close()
            other.close()
        expect(
            f"a hungry lease of the gate above its cap grows past it and keeps its idle tokens while a different lease "
            f"waits: it grows by {grown} and gives {given}",
            grown == 8 and given == 0,
        )
        expect(
            f"a different lease does not grow and gives each idle token above one while a lease of the gate is hungry "
            f"above its cap, and it grows again when the lease of the gate is not hungry: it grows by {other_grown}, "
            f"gives {other_given}, and then grows by {after_grown}",
            other_grown == 0 and other_given == 1 and after_grown == 2,
        )


def planted_leases(pool: heavy.Pool, *gb_per_job: float) -> list[heavy.Lease]:
    """Register one lease of the gate with a cap of the pool size for each memory of a job, and return them."""
    leases = [heavy.Lease(pool, pool.size, True, gb_per_job=gb) for gb in gb_per_job]
    for lease in leases:
        lease.register()
    return leases


def starved_cases(expect: testing.Expect) -> None:
    """Hold the asks of steps of tests over some moments, with a planted clock: only a long ask with no slot is a wait."""
    clock = [0.0]

    def answers(moments: Sequence[Mapping[str, int]]) -> list[bool]:
        """Return the answer for each moment, one second apart."""
        starved = heavy.Starved(lambda: clock[0])
        found = []
        for asks in moments:
            found.append(starved.is_any(asks))
            clock[0] += 1.0
        return found

    long = int(heavy.STARVED_S)
    expect(
        "an ask with no slot is a wait from STARVED_S on", answers([{"a": 4}] * (long + 1)) == [False] * long + [True]
    )
    turns = [{"a": 2}, {"b": 2}] * long
    expect("steps that ask by turns do not wait", not any(answers(turns)))
    grows = [{"a": used} for used in range(2 * long)]
    expect("a step that gets a slot after each ask does not wait", not any(answers(grows)))
    falls = [{"a": used} for used in range(long, -1, -1)]
    expect("a step that asks while its slots go back to others waits", answers(falls)[-1])
    paused = [*[{"a": 4}] * long, {}, *[{"a": 4}] * long]
    expect("an ask that ended starts a new time", not any(answers(paused)))


def budget_cases(expect: testing.Expect) -> None:
    """Hold the budget: the reservations of the pool stay at most its ceiling less RESERVE_GB, and a growth fits in the
    free memory.

    The cases plant leases in a pool and call the admission of the lease directly, with no thread and no time.
    """
    with tempfile.TemporaryDirectory(prefix="heavy-budget-") as work_text:
        work = Path(work_text)
        pool = heavy.Pool(work / "slots", 128, ceiling_gb=40.0)
        pool.directory.mkdir()
        leases = planted_leases(pool, 2.0, 2.0, 2.0, 2.0)
        taken = [lease.take_within_budget(8, reader([40.0])) for lease in leases]
        reserved = sum(lease.held * lease.gb_per_job for lease in leases)
        for lease in leases:
            lease.close()
        expect(
            f"four leases of jobs of 2 GB that start together, before a job holds memory, reserve at most the ceiling "
            f"of 40 GB less RESERVE_GB: they take {taken} and reserve {reserved:.0f} GB",
            taken == [8, 8, 0, 0] and reserved <= 40.0 - heavy.RESERVE_GB,
        )
        loose = heavy.Pool(work / "loose", 128, ceiling_gb=40.0, overcommit=1.5)
        loose.directory.mkdir()
        leases = planted_leases(loose, 2.0, 2.0, 2.0, 2.0)
        taken = [lease.take_within_budget(8, reader([40.0])) for lease in leases]
        held_back = heavy.budget_jobs(loose, 0.0, 14.0, 2.0, 8)
        for lease in leases:
            lease.close()
        expect(
            f"with the overcommit 1.5, the same leases reserve at most 1.5 times the ceiling less RESERVE_GB, and a "
            f"growth still fits in the free memory: they take {taken}, and with 14 GB free one takes {held_back}",
            taken == [8, 8, 8, 0] and held_back == 3,
        )
        host = heavy.host_pool()
        with mock.patch.dict(os.environ, {heavy.POOL_VARIABLE: str(work / "private")}):
            private = heavy.host_pool()
        expect(
            f"the pool of the host takes 30 % more runnable tasks than CPUs and the overcommit of the memory, and a "
            f"private pool takes neither: {host.runnable_limit} tasks for {proc.DEFAULT_JOBS} CPUs",
            os.environ.get(heavy.POOL_VARIABLE) is not None
            or (
                host.runnable_limit == math.floor(proc.DEFAULT_JOBS * 1.3)
                and host.overcommit == heavy.MEMORY_OVERCOMMIT
                and (private.runnable_limit, private.overcommit) == (None, 1.0)
            ),
        )
        steady = heavy.Pool(work / "steady", 128, ceiling_gb=100.0)
        steady.directory.mkdir()
        running, growing = planted_leases(steady, 1.0, 1.0)
        running.take(50)
        running.mark()
        grown = growing.take_within_budget(40, reader([50.0]))
        running.close()
        growing.close()
        expect(
            f"when the 50 jobs of 1 GB of one lease hold their memory and 50 GB stay free, a second lease grows by 40 "
            f"jobs, so the pool does not stop at half of the memory: it takes {grown}",
            grown == 40,
        )
        alone = heavy.Pool(work / "alone", 128, ceiling_gb=100.0)
        alone.directory.mkdir()
        (lone,) = planted_leases(alone, 1.0)
        short = lone.take_within_budget(32, reader([20.0]))
        lone.close()
        expect(
            f"when other processes use the memory and 20 GB stay free, a growth fits in the free memory less "
            f"RESERVE_GB: it takes {short} of 32",
            short == 12,
        )
        mixed = heavy.Pool(work / "mixed", 128)
        mixed.directory.mkdir()
        asks = [list(heavy.asking_tests(mixed).values())]
        build, tests = planted_leases(mixed, heavy.PLACED_GB_PER_JOB, 0.61)
        for is_hungry in (True, False):
            tests.hungry = is_hungry
            tests.mark()
            asks.append(list(heavy.asking_tests(mixed).values()))
        build.close()
        tests.close()
        expect(
            f"a step of tests that asks for slots shows with its used slots, and a build that asks does not: {asks}",
            asks == [[], [tests.used], []],
        )
        beside = heavy.Pool(work / "beside", 128, ceiling_gb=100.0)
        beside.directory.mkdir()
        (counted,) = planted_leases(beside, 1.0)
        counted.outside_gb = lambda: 70.0
        with_outside = counted.take_within_budget(32, reader([100.0]))
        counted.give(counted.held)
        counted.outside_gb = lambda: 200.0
        least = counted.take_within_budget(32, reader([100.0]))
        counted.close()
        expect(
            f"the memory that the compiles of the farm hold counts beside the reservations, and a lease with no slot "
            f"still gets one: {with_outside} of 32 beside 70 GB, and {least} beside 200 GB",
            with_outside == math.floor(30.0 - heavy.RESERVE_GB) and least == 1,
        )
        lent = heavy.Pool(beside.directory, beside.size, beside.ceiling_gb, overcommit=1.5)
        most_gb = (100.0 - heavy.RESERVE_GB) * 1.5
        (lease,) = planted_leases(lent, 1.0)
        lease.outside_gb = lambda: 60.0
        with_held = lease.take_within_budget(128, reader([100.0]))
        lease.mark()
        left_gb = heavy.unreserved_gb(lent)
        lease.close()
        expect(
            f"the memory that a compile really holds counts times the overcommit, because a reservation is a peak: "
            f"{with_held} of 128 beside 60 GB",
            with_held == math.floor(most_gb - 60.0 * 1.5),
        )
        expect(
            f"the leases leave the rest of the limit, divided by the overcommit: {left_gb:.1f} GB",
            math.isclose(left_gb, (most_gb - with_held) / 1.5) and left_gb >= 60.0,
        )
        expect("a pool with no ceiling leaves everything", heavy.unreserved_gb(heavy.Pool(work, 8)) == math.inf)
        markers = pool.directory / heavy.LEASES_NAME
        dead = markers / f"dead{heavy.MARKER_SUFFIX}"
        dead.write_text("    30     32 1 1      1   1024\n", encoding="ascii")
        (fresh,) = planted_leases(pool, 1.0)
        with_dead = fresh.take_within_budget(32, reader([40.0]))
        fresh.give(fresh.held)
        fresh.mark()
        with open(markers / f"old{heavy.MARKER_SUFFIX}", "w", encoding="ascii") as handle:
            fcntl.flock(handle, fcntl.LOCK_EX)
            handle.write("    10     32 1 1      1\n")
            handle.flush()
            with_old = fresh.take_within_budget(32, reader([40.0]))
        fresh.close()
        expect(
            f"a marker with no lock is the marker of a dead lease, so its reservation goes with it, and a live marker "
            f"of older code with no memory field counts each slot at UNKNOWN_GB_PER_JOB: {with_dead} and {with_old}",
            with_dead == 32
            and not dead.exists()
            and with_old == math.floor(40.0 - heavy.RESERVE_GB - 10 * heavy.UNKNOWN_GB_PER_JOB),
        )
        phases = heavy.Pool(work / "phases", 64, ceiling_gb=40.0)
        phases.directory.mkdir()
        builder, peer = planted_leases(phases, 2.0, 1.0)
        built = builder.take_within_budget(16, reader([40.0]))
        before = peer.take_within_budget(32, reader([40.0]))
        builder.set_gb_per_job(1.0)
        after = peer.take_within_budget(32, reader([40.0]))
        rows = [
            path.read_text(encoding="ascii").split() for path in phases.directory.glob(f"leases/*{heavy.MARKER_SUFFIX}")
        ]
        builder.close()
        peer.close()
        expect(
            f"a lease that moves from its build to its tests lowers its memory of a job, and its marker and its "
            f"reservation follow, so a peer grows into the freed memory: the builder takes {built}, the peer {before} "
            f"and then {after} more, and the markers give the megabytes {sorted(row[5] for row in rows)}",
            built == 16 and before == 0 and after == 16 and sorted(row[5] for row in rows) == ["1024", "1024"],
        )
        tiny = heavy.Pool(work / "tiny", 8, ceiling_gb=4.0)
        tiny.directory.mkdir()
        first, second = planted_leases(tiny, 1.0, 1.0)
        minimum = [first.take_within_budget(4, reader([4.0])), second.take_within_budget(4, reader([4.0]))]
        first.close()
        second.close()
        expect(
            f"a lease with no slot takes one slot when no other lease holds a reservation, also with a ceiling below "
            f"the reserve, and waits when one does: {minimum}",
            minimum == [1, 0],
        )
        cgroups = work / "cgroup"
        group = cgroups / "user.slice" / "user-1000.slice"
        (group / "app.scope").mkdir(parents=True)
        gib = 1024**3
        files = {
            cgroups / "user.slice" / "memory.max": "max\n",
            cgroups / "user.slice" / "memory.current": f"{31 * gib}\n",
            group / "memory.max": f"{40 * gib}\n",
            group / "memory.current": f"{30 * gib}\n",
            group / "memory.stat": f"anon {19 * gib}\ninactive_file {10 * gib}\n",
            group / "app.scope" / "memory.max": "max\n",
            group / "app.scope" / "memory.current": f"{1 * gib}\n",
        }
        for path, text in files.items():
            path.write_text(text, encoding="ascii")
        own = work / "self-cgroup"
        own.write_text("0::/user.slice/user-1000.slice/app.scope\n", encoding="ascii")
        meminfo = work / "meminfo"
        meminfo.write_text(f"MemTotal: {64 * 1024 * 1024} kB\nMemAvailable: {50 * 1024 * 1024} kB\n", encoding="ascii")
        chain = [path.relative_to(cgroups).as_posix() for path in heavy.cgroup_chain(own, cgroups)]
        free = heavy.available_gb(meminfo, own, cgroups)
        ceiling = heavy.memory_ceiling_gb(meminfo, own, cgroups)
        expect(
            f"the chain of control groups goes from the own group to the user slice, the free memory is the smallest "
            f"of MemAvailable and each limit less its use plus its inactive page cache, and the ceiling is the smallest "
            f"of MemTotal and each limit: the chain {chain}, free {free} GB, ceiling {ceiling} GB",
            chain == ["user.slice/user-1000.slice/app.scope", "user.slice/user-1000.slice", "user.slice"]
            and free == 20.0
            and ceiling == 40.0,
        )
        (group / "memory.high").write_text(f"{36 * gib}\n", encoding="ascii")
        (group / "app.scope" / "memory.high").write_text("max\n", encoding="ascii")
        throttled_free = heavy.available_gb(meminfo, own, cgroups)
        throttled_ceiling = heavy.memory_ceiling_gb(meminfo, own, cgroups)
        (group / "memory.high").write_text(f"{48 * gib}\n", encoding="ascii")
        above_free = heavy.available_gb(meminfo, own, cgroups)
        above_ceiling = heavy.memory_ceiling_gb(meminfo, own, cgroups)
        expect(
            f"a group whose memory.high is below its memory.max limits the pool at memory.high, where the kernel "
            f"throttles each task of the group, and a memory.high of max or above memory.max changes nothing: free "
            f"{throttled_free} and {above_free} GB, ceiling {throttled_ceiling} and {above_ceiling} GB",
            throttled_free == 16.0 and throttled_ceiling == 36.0 and above_free == 20.0 and above_ceiling == 40.0,
        )


def priority_cases(expect: testing.Expect) -> None:
    """Hold the priority of the gate in the pool and the turnstile.

    A lease that is not of the gate gives its idle slots to a waiting lease of the gate at once.  An exclusive step
    that waits stops each new lease, and runs after the lease in flight.
    """
    with tempfile.TemporaryDirectory(prefix="heavy-priority-") as work_text:
        root = Path(work_text)
        pool = heavy.Pool(root / "slots", 4)

        def gate_after_other() -> tuple[int, float]:
            """Hold a lease of each slot that is not of the gate, and start a lease of the gate in a thread."""
            got: list[tuple[int, float]] = []
            with heavy.leased(root, 4, pool, reader([MUCH_MEMORY_GB])) as other:
                testing.wait_until(lambda: other is not None and other.lease.held == pool.size, limit_s=5.0)

                def gate_lease() -> None:
                    """Wait for a lease of the gate, and keep its first slots and its wait."""
                    with heavy.leased(root, 4, pool, reader([MUCH_MEMORY_GB]), is_gate=True) as share:
                        if share is not None:
                            got.append((share.lease.held, share.wait_s))

                worker = threading.Thread(target=gate_lease)
                worker.start()
                worker.join(10.0)
            return got[0] if got else (0, -1.0)

        (held, wait_s), _ = testing.captured(gate_after_other)
        expect(
            f"a lease that holds each slot idle gives them to a waiting lease of the gate at once: {held} slots after "
            f"{wait_s:.2f} s",
            held >= 1 and 0.0 <= wait_s < heavy.IDLE_TICKS * heavy.TICK_S,
        )
        order: list[str] = []
        lease_free = threading.Event()

        def writer() -> None:
            """Run an exclusive step after the lease in flight."""
            with heavy.heavy_lock(root):
                order.append("step")

        def late_lease() -> None:
            """Start a lease after the step waits."""
            with heavy.leased(root, 1, pool, reader([MUCH_MEMORY_GB])):
                order.append("late lease")

        def run() -> None:
            """Hold a lease, start a waiting step, then a late lease, and end the first lease."""
            with heavy.leased(root, 1, pool, reader([MUCH_MEMORY_GB])):
                step = threading.Thread(target=writer)
                step.start()
                testing.wait_until(lambda: has_waiter(heavy.lock_path(root)), limit_s=5.0)
                late = threading.Thread(target=late_lease)
                late.start()
                time.sleep(4 * heavy.WAIT_S)
                order.append("first lease ends")
            lease_free.set()
            step.join(10.0)
            late.join(10.0)

        testing.captured(run)
        expect(
            f"a waiting exclusive step stops a new lease, and runs when the lease in flight ends: {order}",
            order == ["first lease ends", "step", "late lease"],
        )


def start_cases(expect: testing.Expect) -> None:
    """Hold the start of a lease beside a waiting lease of the gate: it starts with one free slot (the pool)."""
    with tempfile.TemporaryDirectory(prefix="heavy-start-") as work_text:
        root = Path(work_text)
        pool = heavy.Pool(root / "slots", 8)
        waiting = heavy.Lease(pool, 8, True)
        waiting.register()
        stop = threading.Event()
        timer = threading.Timer(3.0, stop.set)
        timer.start()

        def run() -> int:
            """Wait for a lease that is not of the gate, and give its slots, or 0 when the stop came first."""
            with heavy.leased(root, 8, pool, reader([MUCH_MEMORY_GB]), stop) as share:
                return 0 if share is None else share.lease.held

        held, _ = testing.captured(run)
        timer.cancel()
        waiting.close()
        expect(
            f"a lease that is not of the gate starts with one free slot while a lease of the gate waits: {held} slots",
            held == 1,
        )


def starved_lease_cases(expect: testing.Expect) -> None:
    """Hold the fair share of a gate lease on a host with no room: it grows to its share, and its peers give slots back.

    The pool has 64 slots and a runnable limit of 32, so the leases of the gate share 32 slots.  The late lease has the
    weight 4 and holds 1 slot.  Two leases of the weight 1 took 20 slots each before it.  The fair shares are 21, 5 and
    5 slots.  The case calls the pump counts on the markers, with no time.
    """
    no_room = -50
    with tempfile.TemporaryDirectory(prefix="heavy-starved-") as work_text:
        pool = heavy.Pool(Path(work_text) / "slots", 64, runnable_limit=32)
        pool.directory.mkdir()
        late = heavy.Lease(pool, 64, True, weight=4)
        early, other = (heavy.Lease(pool, 64, True) for _ in range(2))
        try:
            for lease, count in ((late, 1), (early, 20), (other, 20)):
                lease.register()
                lease.take(count)
                lease.hungry = True
                lease.mark()
            early_demand = early.demand()
            early_grown = heavy.grown_count(early, early_demand, pool.size, no_room)
            is_giving = heavy.must_give_back(early, early_demand)
            given = heavy.pulled_count(early, early_demand, early.held, 0)
            late_grown = [heavy.grown_count(late, late.demand(), pool.size, no_room)]
            for count in (15, 5):
                late.take(count)
                late.mark()
                late_grown.append(heavy.grown_count(late, late.demand(), pool.size, no_room))
            is_giving_after = heavy.must_give_back(early, early.demand())
        finally:
            for lease in (late, early, other):
                lease.close()
    expect(
        f"on a host with no room, a gate lease of the weight 4 with 1 slot doubles its slots up to its share of 21 of "
        f"32 slots, and not past it: it grows by {late_grown} at 1, 16 and 21 slots",
        late_grown == [1, 5, 0],
    )
    expect(
        f"a gate lease above its share does not grow and gives slots back while the late lease is below its share, and "
        f"it keeps them after that: it grows by {early_grown}, gives {given} idle tokens, waits for more: {is_giving}, "
        f"and then: {is_giving_after}",
        (early_grown, given, is_giving, is_giving_after) == (0, 15, True, False),
    )


def memory_share_cases(expect: testing.Expect) -> None:
    """Hold the fair share of the gate leases when the memory budget ends before the slots.

    The budget holds 60 GB.  Two leases with jobs of 1 GB reserved all of it with 30 slots each.  The late lease has
    jobs of 2 GB and one slot.  Each lease shares 20 GB: 20 slots of the first two, and 10 slots of the late one.  The
    case calls the pump counts on the markers, with no time.
    """
    with tempfile.TemporaryDirectory(prefix="heavy-memory-share-") as work_text:
        pool = heavy.Pool(Path(work_text) / "slots", 256, ceiling_gb=heavy.RESERVE_GB + 60.0)
        pool.directory.mkdir()
        early, other, late = planted_leases(pool, 1.0, 1.0, 2.0)
        try:
            for lease, count in ((early, 30), (other, 30), (late, 1)):
                lease.take(count)
                lease.hungry = True
                lease.mark()
            demand = early.demand()
            shares = [early.fair_slots(demand), late.fair_slots(late.demand())]
            is_giving = heavy.must_give_back(early, demand)
            given = heavy.pulled_count(early, demand, early.held, 0)
            late_grown = heavy.grown_count(late, late.demand(), pool.size)
            refused = late.take_within_budget(late_grown, reader([None]))
            for lease in (early, other):
                lease.give(given)
                lease.mark()
            taken = late.take_within_budget(late_grown, reader([None]))
        finally:
            for lease in (early, other, late):
                lease.close()
    expect(
        f"three gate leases share 60 GB, so the fair shares are 20 jobs of 1 GB and 10 jobs of 2 GB, and a lease of 30 "
        f"slots gives 10 back: the shares {shares}, {given} idle tokens, waits for more: {is_giving}",
        (shares, given, is_giving) == ([20, 10], 10, True),
    )
    expect(
        f"the late lease takes no slot while the others reserve the budget, and it grows after they gave slots back: "
        f"{refused} and then {taken}",
        refused == 0 and taken == 1,
    )


def load_cases(expect: testing.Expect) -> None:
    """Hold the load: a lease starts and grows only into the room below the runnable limit of the pool.

    The counts read planted files and planted markers with no time.  The live case gives a lease of a planted pool a
    planted reader of the runnable tasks.  Each step waits for a state of the pool, and STATE_LIMIT_S is only the guard
    against a hang.  A worker holds its slot, so a host at a high load gives the pump no idle token.
    """
    with tempfile.TemporaryDirectory(prefix="heavy-load-") as work_text:
        work = Path(work_text)
        loadavg = work / "loadavg"
        loadavg.write_text("310.00 300.00 290.00 387/4012 123456\n", encoding="ascii")
        busy_read = heavy.runnable_tasks(loadavg)
        loadavg.write_text("310.00 300.00\n", encoding="ascii")
        short_read = heavy.runnable_tasks(loadavg)
        missing_read = heavy.runnable_tasks(work / "missing")
        limited = heavy.Pool(work / "slots", 64, runnable_limit=32)
        rooms = [heavy.room_of(limited, value) for value in (387.0, 20.0, None)]
        rooms.append(heavy.room_of(heavy.Pool(work / "plain", 64), 387.0))
        starts = [heavy.start_count(limited, 32, value) for value in (387.0, 30.0, 0.0, None)]
        expect(
            f"the runnable tasks are the fourth field of /proc/loadavg, the room is the runnable limit less them, a "
            f"pool with no limit has no room limit, and a start takes at most the room with one slot as the least: "
            f"reads {busy_read}, {short_read}, {missing_read}, rooms {rooms}, starts {starts}",
            busy_read == 387.0
            and short_read is None
            and missing_read is None
            and rooms == [-355, 12, None, None]
            and starts == [1, 2, heavy.START_SLOTS, heavy.START_SLOTS],
        )
        limited.directory.mkdir()
        growing, peer, other = (heavy.Lease(limited, 64, True) for _ in range(3))
        try:
            for lease in (growing, peer, other):
                lease.register()
                lease.take(12)
                lease.hungry = True
                lease.mark()
            demand = growing.demand()
            grown = [heavy.grown_count(growing, demand, 64, room) for room in (None, 100, 6, 1, 0, -50)]
        finally:
            for lease in (growing, peer, other):
                lease.close()
        expect(
            f"a hungry lease of the gate above its fair share, with two hungry peers, doubles its 12 slots with no room "
            f"limit or a large room, takes a third of the room rounded up, and does not grow with no room: {grown} "
            f"with {demand.hungry} hungry peers",
            demand.hungry == 2 and grown == [12, 12, 2, 1, 0, 0],
        )
        live = heavy.Pool(work / "live", 8, runnable_limit=8)
        runnable = [20.0]
        samples: list[int] = []
        steps: list[bool] = []
        is_held = threading.Event()
        finish = threading.Event()
        shares: list[heavy.Share] = []

        def held() -> int:
            """Give the slots of the lease at this time, and keep them."""
            sample = shares[0].lease.held if shares else 0
            samples.append(sample)
            return sample

        def job() -> None:
            """Hold a lease of the pool whose workers take each token, until the finish event."""
            with heavy.leased(work, live.size, live, reader([MUCH_MEMORY_GB]), runnable=lambda: runnable[0]) as share:
                if share is None:
                    is_held.set()
                    return
                shares.append(share)
                stops = [threading.Event() for _ in range(live.size)]
                workers = [threading.Thread(target=held_until, args=(share.client, stop)) for stop in stops]
                for worker in workers:
                    worker.start()
                is_held.set()
                finish.wait()
                for stop in stops:
                    stop.set()
                for worker in workers:
                    worker.join()

        def run() -> None:
            """Start the job on a busy host, keep it busy for some ticks, then make the host quiet."""
            thread = threading.Thread(target=job)
            thread.start()
            steps.append(is_held.wait(STATE_LIMIT_S))
            steps.append(held() == 1)
            # Eight ticks of the pump on the busy host: the lease stays at one slot.
            time.sleep(8 * heavy.TICK_S)
            steps.append(held() == 1)
            runnable[0] = 0.0
            steps.append(testing.wait_until(lambda: held() == live.size, limit_s=STATE_LIMIT_S))
            finish.set()
            thread.join()

        testing.captured(run)
        expect(
            f"on a host with 20 runnable tasks and a limit of 8, a lease whose job uses each token starts with one slot "
            f"and does not grow, and it grows to the pool when the host is quiet: the steps {steps}, the last samples "
            f"{samples[-5:]}",
            steps == [True] * 4,
        )


def most_held(opened: Callable[[], contextlib.AbstractContextManager[heavy.Share | None]], wanted: int) -> int:
    """Return the most slots that 8 workers of a lease hold at one time, after a wait for more than `wanted` of them.

    Each worker takes one slot of the jobserver of the lease and holds it until the end.  The wait ends when more than
    `wanted` workers hold a slot, or after CAP_TICKS ticks of the pump, which give a lease that grows the time to grow.
    """
    lock = threading.Lock()
    holding = [0]
    most = [0]
    stop = threading.Event()

    def work(client: jobserver.Client) -> None:
        """Take one slot, count it while it is held, and hold it until the stop event."""
        with client.held(stop) as is_held:
            if not is_held:
                return
            with lock:
                holding[0] += 1
                most[0] = max(most[0], holding[0])
            stop.wait()
            with lock:
                holding[0] -= 1

    def run() -> None:
        """Hold the lease, start the workers, wait, and stop them."""
        with opened() as share:
            if share is None:
                return
            workers = [threading.Thread(target=work, args=(share.client,)) for _ in range(CAP_WORKERS)]
            for worker in workers:
                worker.start()
            testing.wait_until(lambda: most[0] > wanted, limit_s=CAP_TICKS * heavy.TICK_S)
            stop.set()
            for worker in workers:
                worker.join()

    testing.captured(run)
    return most[0]


def lent_cases(expect: testing.Expect) -> None:
    """Hold the lent slots: the limits and the budget count only the slots whose jobs use this host.

    The budget holds 60 GB for two gate leases with jobs of 1 GB, so the fair share is 30 slots each.  The first lease
    holds 40 slots, and 20 of them are lent.  The last case lends the two slots of a capped lease, and the pump then
    gives it two more.
    """
    with tempfile.TemporaryDirectory(prefix="heavy-lent-") as work_text:
        work = Path(work_text)
        pool = heavy.Pool(work / "slots", 128, ceiling_gb=heavy.RESERVE_GB + 60.0)
        pool.directory.mkdir()
        lender, other = planted_leases(pool, 1.0, 1.0)
        try:
            lender.take(40)
            other.take(1)
            for lease in (lender, other):
                lease.hungry = True
                lease.mark()
            full = heavy.must_give_back(lender, lender.demand()), heavy.grown_count(lender, lender.demand(), pool.size)
            lender.lent = 20
            lender.mark()
            seen = [(marker.used, marker.reserved_gb) for marker in other.markers()]
            lent = heavy.must_give_back(lender, lender.demand()), heavy.grown_count(lender, lender.demand(), pool.size)
            taken = other.take_within_budget(60, reader([None]))
        finally:
            lender.close()
            other.close()
        held = 0
        with heavy.step_leased(work, 2, heavy.Pool(work / "small", 16), reader([MUCH_MEMORY_GB])) as share:
            assert share is not None
            path = str(share.server.path)
            with share.client.held(), share.client.held(), lending.lent_slot(path), lending.lent_slot(path):
                testing.wait_until(lambda: share.lease.held >= 4)
                held = share.lease.held
    expect(f"the marker gives the used slots, and the budget counts them: {seen}", seen == [(20, 20.0)])
    expect(
        f"a lease above its fair share gives slots back, and one that lent 20 of its 40 slots grows to its share: "
        f"{full} and then {lent}",
        (full, lent) == ((True, 0), (False, 10)),
    )
    expect(f"the other lease takes the 39 GB that the lent slots leave: {taken}", taken == 39)
    expect(f"a capped lease of 2 slots that lends both gets 2 more: {held}", held == 4)


def yield_cases(expect: testing.Expect) -> None:
    """Hold the other leases beside a build whose compiles the farm places.

    The marker of the build shows almost no memory.  So a lease that is not of the gate must keep one job until the
    build ends, and a lease of the gate must not count the build as one that waits.
    """
    with tempfile.TemporaryDirectory(prefix="heavy-yield-") as work_text:
        pool = heavy.Pool(Path(work_text) / "slots", 128, ceiling_gb=heavy.RESERVE_GB + 60.0)
        pool.directory.mkdir()
        build, tests = planted_leases(pool, heavy.PLACED_GB_PER_JOB, 1.0)
        agent = heavy.Lease(pool, 64, False, gb_per_job=1.0)
        agent.register()
        try:
            build.least = 30
            build.take(30)
            tests.take(4)
            agent.take(4)
            for lease in (build, tests):
                lease.hungry = False
                lease.mark()
            [marker] = (pool.directory / heavy.LEASES_NAME).glob(f"{build._marker_path.name}")
            words = len(marker.read_text(encoding="ascii").split())
            demand = agent.demand()
            during = heavy.grown_count(agent, demand, 64), heavy.must_give_back(agent, demand)
            seen = tests.demand()
            others = seen.hungry_gate, seen.waiting_gate, seen.peers_below_fair
            build.set_gb_per_job(1.0)
            demand = agent.demand()
            after = heavy.grown_count(agent, demand, 64), heavy.must_give_back(agent, demand)
        finally:
            for lease in (build, tests, agent):
                lease.close()
    expect(f"the marker has the six numbers that a tree with older code reads: {words}", words == 6)
    expect(
        f"a lease of other work gives its slots back during a placed build, and it grows after it: {during}, {after}",
        (during, after) == ((0, True), (4, False)),
    )
    expect(f"a lease of the gate makes no room for a placed build: {others}", others == (0, 0, 0))


def quiet_cases(expect: testing.Expect) -> None:
    """Hold the quiet part of the host for the other leases while a lease of the gate is hungry.

    The host takes 40 runnable tasks, and the other leases can use it up to 24 of them and up to 10.5 GB.  Each number
    below is the growth of a lease with 2 slots, if it gives slots back, and the idle tokens of 2 that it gives.
    """
    with tempfile.TemporaryDirectory(prefix="heavy-quiet-") as work_text:
        # The half of a GB keeps the ten jobs of the last case below the limit for each rounding.
        budget_gb = 10.5 / heavy.QUIET_MEMORY_PART
        pool = heavy.Pool(
            Path(work_text) / "slots", 64, heavy.RESERVE_GB + budget_gb, runnable_limit=40, quiet_limit=24
        )
        pool.directory.mkdir()
        gate_lease = heavy.Lease(pool, 32, True, gb_per_job=1.0)
        agent, peer = (heavy.Lease(pool, 32, False, gb_per_job=1.0) for _ in range(2))
        try:
            for lease in (gate_lease, agent, peer):
                lease.register()
                lease.take(2)
                lease.mark()

            def counts(tasks: float) -> tuple[int, bool, int]:
                """Return the three numbers of the agent on a host with some runnable tasks."""
                room = heavy.room_of(pool, tasks)
                demand = agent.demand(room)
                given = heavy.pulled_count(agent, demand, 2, 0)
                return heavy.grown_count(agent, demand, 32, room), heavy.must_give_back(agent, demand), given

            found = {tasks: counts(tasks) for tasks in (4.0, 23.0, 24.0, 30.0)}
            agent.take(6)
            shared = counts(4.0)
            peer.hungry = False
            peer.mark()
            full = counts(4.0)
            agent.gb_per_job = 2.0
            past = counts(4.0)
        finally:
            for lease in (gate_lease, agent, peer):
                lease.close()
    expect(
        f"while a lease of the gate waits, a different lease grows on a quiet host, keeps its slots at the quiet limit, "
        f"and goes down to one job above it: {found}",
        found == {4.0: (2, False, 0), 23.0: (1, False, 0), 24.0: (0, False, 0), 30.0: (0, True, 1)},
    )
    expect(f"a lease above its half gives slots to a second lease that waits: {shared}", shared == (0, True, 2))
    expect(
        f"the other leases do not grow past their part of the memory, and they give slots back above it: {full}, {past}",
        full == (0, False, 0) and past == (0, True, 2),
    )


def short_cases(expect: testing.Expect) -> None:
    """Hold a lease in a short memory: it gives back each slot above its least one, and it grows again after that time.

    The memory of the pool is short below 20 GB.  Each of 16 workers takes a slot for one short job after the other, so
    no token stays idle, as in a build with a long queue.  Each step waits for a state of the pool and not for a time.
    """
    finish = threading.Event()
    free_gb = [MUCH_MEMORY_GB]
    held: list[heavy.Share] = []

    def do_jobs(share: heavy.Share) -> None:
        """Take a slot for one short job after the other until the end of the case."""
        while not finish.is_set():
            with share.client.held(finish) as is_held:
                if is_held:
                    time.sleep(0.02)

    def hold_lease(root: Path, pool: heavy.Pool) -> None:
        """Hold the lease with its workers until the end of the case."""
        with heavy.leased(root, 16, pool, lambda: free_gb[0], stop=finish, is_capped=True) as share:
            if share is None:
                return
            held.append(share)
            workers = [threading.Thread(target=do_jobs, args=(share,)) for _ in range(16)]
            for worker in workers:
                worker.start()
            for worker in workers:
                worker.join()

    def holds(count: int) -> bool:
        """Tell if the lease holds exactly so many slots now."""
        return bool(held) and held[0].lease.held == count

    steps: list[bool] = []
    with tempfile.TemporaryDirectory(prefix="heavy-short-") as work_text:
        root = Path(work_text)
        pool = heavy.Pool(root / "slots", 64, short_gb=20.0)
        holder = threading.Thread(target=hold_lease, args=(root, pool))

        def run() -> None:
            """Change the free memory, and wait for the slots of the lease after each change."""
            holder.start()
            try:
                for memory_gb, count in ((MUCH_MEMORY_GB, 16), (19.0, 1), (21.0, 16)):
                    free_gb[0] = memory_gb
                    steps.append(testing.wait_until(functools.partial(holds, count), limit_s=STATE_LIMIT_S))
            finally:
                finish.set()
                holder.join()

        testing.captured(run)

        def is_short(pool: heavy.Pool, is_gate: bool, memory_gb: float | None) -> bool:
            """Tell if the memory is short for a lease of a class."""
            return heavy.is_memory_short(heavy.Lease(pool, 4, is_gate), lambda: memory_gb)

        answers = [is_short(pool, False, memory_gb) for memory_gb in (19.9, 20.0, None)]
        others = is_short(pool, True, 1.0), is_short(heavy.Pool(root / "slots", 64), False, 1.0)
    expect(
        f"a busy lease goes from 16 slots to one in a short memory, and back to 16 after it: {steps}",
        steps == [True, True, True],
    )
    expect(f"the memory is short only below the limit: {answers}", answers == [True, False, False])
    expect(f"a lease of the gate and a pool with no limit know no short memory: {others}", others == (False, False))
    with heavy.private_pool():
        private = heavy.host_pool().short_gb
    with testing.environment_variable(heavy.POOL_VARIABLE, None):
        host = heavy.host_pool()
    expect("a private pool has no limit of a short memory", private is None)
    expect(
        "the pool of the host has a part of its ceiling as the limit",
        host.ceiling_gb is None or host.short_gb == host.ceiling_gb * heavy.SHORT_MEMORY_PART,
    )


def cap_cases(expect: testing.Expect) -> None:
    """Hold the cap of the lease of a command, and the burst of a lease of the gate."""
    with tempfile.TemporaryDirectory(prefix="heavy-cap-") as work_text:
        work = Path(work_text)
        command_pool = heavy.Pool(work / "command", 16)
        gate_pool = heavy.Pool(work / "gate", 16)

        def quiet() -> float:
            """Give no runnable task: the host is quiet, so the load does not hold a growth."""
            return 0.0

        command = most_held(
            lambda: heavy.step_leased(work, 2, command_pool, reader([MUCH_MEMORY_GB]), runnable=quiet), 2
        )
        gate = most_held(
            lambda: heavy.leased(work, 2, gate_pool, reader([MUCH_MEMORY_GB]), is_gate=True, runnable=quiet), 2
        )
    expect(
        f"the lease of a command with 2 jobs on a quiet pool of 16 slots with much memory never lets more than 2 of "
        f"{CAP_WORKERS} workers hold a slot at one time: {command} at most",
        command == 2,
    )
    expect(
        f"a lease of the gate with the cap 2 on the same pool still grows past its cap: {gate} workers at one time",
        gate > 2,
    )


def later_memory_cases(expect: testing.Expect) -> None:
    """Hold the most slots of a lease whose jobs need less memory later (later_gb of leased()).

    The free memory holds 6 jobs of 2 GB, or 24 jobs of 0.5 GB.  The second part takes slots of a planted lease with
    no thread and no time: before the change of its memory, the budget gives it 6 slots, and after it 24.
    """
    build_gb, test_gb = 2.0, 0.5
    free_gb = heavy.RESERVE_GB + 12.0
    with tempfile.TemporaryDirectory(prefix="heavy-later-") as work_text:
        work = Path(work_text)

        def most_jobs(name: str, later_gb: float | None, is_capped: bool) -> int:
            """Return the most slots of a lease of the gate with a cap of the pool size."""

            def run() -> int:
                """Hold the lease, and read the jobs of its share."""
                pool = heavy.Pool(work / name, 64)
                with heavy.leased(
                    work,
                    64,
                    pool,
                    reader([free_gb]),
                    is_gate=True,
                    gb_per_job=build_gb,
                    is_capped=is_capped,
                    later_gb=later_gb,
                ) as share:
                    return -1 if share is None else share.jobs

            result, _ = testing.captured(run)
            return result

        jobs = [most_jobs("none", None, False), most_jobs("later", test_gb, False), most_jobs("capped", test_gb, True)]
        pool = heavy.Pool(work / "budget", 64, ceiling_gb=free_gb)
        pool.directory.mkdir()
        (lease,) = planted_leases(pool, build_gb)
        try:
            lease.take_within_budget(64, reader([None]))
            held = [lease.held]
            lease.set_gb_per_job(test_gb)
            lease.take_within_budget(64, reader([None]))
            held.append(lease.held)
        finally:
            lease.close()
    expect(
        f"with memory for 6 jobs of {build_gb} GB or 24 jobs of {test_gb} GB, the most slots of a lease come from the "
        f"smaller memory that it gets later, and a capped lease keeps its cap: {jobs}",
        jobs == [6, 24, 6],
    )
    expect(
        f"the budget gives such a lease 6 slots while its jobs need {build_gb} GB, and 24 slots after the change: "
        f"{held}",
        held == [6, 24],
    )


def held_until(client: jobserver.Client, stop: threading.Event) -> None:
    """Take one slot of a jobserver, and hold it until the stop event."""
    with client.held(stop) as is_held:
        if is_held:
            stop.wait()


def main(argv: list[str]) -> int:
    """Run each case, and return 0 when each case holds."""
    return testing.run(
        __name__.removeprefix("assay."),
        argv,
        (
            memory_cases,
            large_job_cases,
            command_cases,
            step_cases,
            lock_cases,
            nfs_cases,
            gate_cases,
            window_cases,
            watch_cases,
            churn_cases,
            exit_cases,
            stop_cases,
            build_directory_cases,
            build_lock_cases,
            lease_cases,
            kill_cases,
            fair_cases,
            weight_cases,
            limited_share_cases,
            busy_share_cases,
            gate_first_cases,
            budget_cases,
            starved_cases,
            priority_cases,
            start_cases,
            starved_lease_cases,
            memory_share_cases,
            later_memory_cases,
            load_cases,
            cap_cases,
            lent_cases,
            yield_cases,
            quiet_cases,
            short_cases,
        ),
        is_lock_test=True,
    )
